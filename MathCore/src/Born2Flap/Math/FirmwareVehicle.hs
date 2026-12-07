{-# LANGUAGE DerivingStrategies #-}
{-# LANGUAGE StrictData #-}

-- | The full "simulation in the simulation": firmware mixer â†’ servo actuator
-- â†’ wing aerodynamics â†’ aerodynamic hinge torque feeding back into the servo.
--
-- The mixer derived from PteronautOS, with simulator glide/timing extensions,
-- reacts to RC pilot input; its wing-servo
-- commands are realised by a servo model that *struggles* against the real
-- aerodynamic hinge torque the wings produce; and the resulting actual flap
-- angle drives the wing physics. Servo, wing size, and battery are all
-- selectable. Coefficients and actuator parameters remain provisional and
-- require calibration against physical measurements.
module Born2Flap.Math.FirmwareVehicle
  ( FirmwareVehicleState(..)
  , defaultFirmwareVehicleState
  , stepFirmwareVehicle
  , stepFirmwareVehicleWithMassInertia
  , stepFirmwareVehicleWithInertia
  , stepFirmwareVehicleQuad
  , hingeTorque
  , tailSurface
  , TailField(..), kestrelTailLoads
  , transportAirfields
  , mantaTailFlexTable, mantaTailFlexStations
  ) where

import Data.List (foldl')
import Data.IORef (IORef, newIORef, readIORef, atomicModifyIORef')
import System.IO.Unsafe (unsafePerformIO)
import Born2Flap.Math.LiftField (PressureField(..), transportVector)
import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Firmware
import Born2Flap.Math.Servo
import Born2Flap.Math.Motor
import Born2Flap.Math.RollDynamics (solveImplicitSystemCached, SolverSpec(..), defaultSolverSpec)
import Born2Flap.Math.SpatialDynamics (spatialSystem, tailFluidInertia, multiply)
import Born2Flap.Math.Matrix (Mat, matZero, matAdd, matIndex)
import Born2Flap.Math.Model (WingModel(..))
import Born2Flap.Math.Airframe
  ( airframeMasses, tailRootX, tailOutline, tailSamples
  , mantaNoseX, mantaBodyOutline, mantaBodySamples
  , mantaTailRootX, mantaTailOutline, mantaTailSamples )
import Born2Flap.Math.Structure (integrateFlapBeam, stepElasticMode)
import Born2Flap.Math.Planform
  ( referenceWingMassKg, shapeAspectRatio, WingShape(..), SpanStation(..) )
import Born2Flap.Math.Wake
  ( Wake(..), WakeSection(..), emptyWake, wakeVelocityBatch, advanceWake )
import Born2Flap.Math.Simulation
import Born2Flap.Math.Section (zeroLiftAngle, sectionPitchMomentCoeff)
import Born2Flap.Math.Waveform (OscillatorState(..), limiarFromFerocities)
import Born2Flap.Math.PhaseEnvelope
import Born2Flap.Math.ResponsePhase
import Born2Flap.Math.Vehicle
  ( VehicleInput(..), VehicleOutput(..)
  , StripState(..), StripResult(..), initialStrips
  , WingSystem(..), prepareWingSystem, stepCoupledWing, wingRootHeight, airDensity, surfaceSkinCd, surfacePressure
  , stripCount, wristFoldFraction
  , finiteWingLiftSlope, rollLiftSlopeRatio, inducedDragCoefficient
  , addVec, crossVec, scaleVec, magnitude, zeroVec, radians )

data FirmwareVehicleState = FirmwareVehicleState
  { fvTangent         :: !(Maybe [[Double]])
  , fvSolverSpec      :: !SolverSpec      -- ^ Newton tolerance + iteration budget (host-tunable)
  , fvStripCount      :: !Int             -- ^ active spanwise strip resolution (4..16, host-tunable)
  , fvAeroDetail      :: !Int             -- ^ unsteady aero fidelity tier 0..2 (host-tunable)
  , fvWakeModel       :: !Int             -- ^ free-wake fidelity tier: 0 off Â· 1 coarse Â· 2 full (host-tunable)
  , fvPrevDelta       :: !Vec3            -- ^ previous solved CG velocity change (warm start for dvx,dvy,dvz)
  , fvFirmware        :: !FirmwareState
  , fvServoLeft       :: !ServoState
  , fvServoRight      :: !ServoState
  , fvLeftStrips      :: ![StripState]
  , fvRightStrips     :: ![StripState]
  , fvLeftStripForceMag  :: ![Double]  -- ^ per-strip |aero force| [N] rootâ†’tip, last step (audio drive)
  , fvRightStripForceMag :: ![Double]
  , fvLeftHingeTorqueNm  :: !Double   -- ^ aero load fed to the servo next step
  , fvRightHingeTorqueNm :: !Double
  , fvMotorCurrentA   :: !Double     -- ^ previous solved motor current, for supply sag
  , fvBatterySoc      :: !Double     -- ^ 0..1, drains under servo current
  , fvBatteryBoost    :: !Double     -- ^ 0..1, LiPo burst reservoir (C-rating headroom)
  , fvPhaseEnvelope   :: !PhaseEnvelopeState  -- ^ ONDAS A-layer
  , fvResponsePhase   :: !ResponsePhaseState  -- ^ read-only response-phase diagnostic (no controller output)
  , fvFlapHz          :: !Double              -- ^ commanded flap cadence [Hz] from the mixer (servo-capped); glide reports the soar-pump Hz
  , fvTailIncidenceDeg :: !Double             -- ^ actual common tail incidence for the rendered fan
  , fvTailBendQ :: !Double                    -- ^ flexible manta tail tip deflection [m] (out-of-plane, tip-up +)
  , fvTailBendV :: !Double                    -- ^ flexible manta tail tip deflection rate [m/s]
  , fvTailFields :: ![TailField]              -- ^ exact solved fixed-fan force diagnostics
  , fvBodyFields :: ![TailField]              -- ^ exact solved lifting-body (fuselage membrane) force diagnostics
  , fvExternalForce :: !Vec3                 -- ^ surface forces before host added-mass/recoil conversion
  , fvSolvedBodyRates :: !Vec3               -- ^ converged spatial rates, before host impulse conversion
  , fvDriveTorques :: !(Double,Double)       -- ^ signed motor torques, including static holding torque
  , fvRollBalance :: ![Double]              -- ^ external, gravity, bias, body, hinges, other inertia, drives
  , fvMassFrame :: !(Maybe (Double,Double,Double)) -- ^ CG x, dry pitch/yaw inertia; absent = fixture fallback (cg 0, host inertia for pitch/yaw)
  , fvWingCamberBias :: !(Double,Double) -- ^ left/right built-in camber addition, fraction of chord
  , fvPreviousDifferenceTarget :: !(Maybe Double) -- ^ previous commanded half-difference, radians
  , fvHangDelta     :: !Double        -- ^ fuselage roll RELATIVE to the wing plane [rad] (shoulder-hinge pendulum)
  , fvHangDeltaRate :: !Double        -- ^ [rad/s]
  , fvPropulsion    :: !PropulsionType -- ^ servo pair vs. single gearbox crank
  , fvMotor         :: !MotorSpec      -- ^ gearbox motor (ignored in servo propulsion)
  , fvGearboxAmpDeg :: !Double         -- ^ fixed flap amplitude [deg] (gearbox only)
  , fvGearboxCentreDeg :: !Double      -- ^ fixed stroke centre/dihedral [deg] (gearbox only)
  , fvUnisonDihedralRad :: !Double     -- ^ current unison stroke-centre dihedral [rad], spring-lay backdrive (gearbox only)
  , fvCrankPhase    :: !Double         -- ^ crank angle Î¸ [rad] (gearbox only)
  , fvCrankRate     :: !Double         -- ^ crank cadence Ï‰ [rad/s] (gearbox only)
  , fvElevonCantDeg :: !Double         -- ^ split-elevon V-angle (dihedral +, anhedral -) [deg] (gearbox only)
  , fvElevonDifferentialDeg :: !Double -- ^ roll+yaw elevon differential [deg], gearbox output
  , fvArticulated    :: !Bool          -- ^ articulated wrist hinge present (fold DOF)
  , fvFoldLeftRad    :: !Double        -- ^ left hand-wing fold angle [rad], droop + (spring-lay)
  , fvFoldRightRad   :: !Double        -- ^ right hand-wing fold angle [rad], droop +
  , fvFoldSpringK    :: !Double        -- ^ wrist torsional spring stiffness [NÂ·m/rad]
  , fvFoldMaxDeg     :: !Double        -- ^ max fold angle [deg]
  , fvFoldEngageDeg  :: !Double        -- ^ engagement flap angle [deg], negated (fold begins at flapDeg = -engageDeg)
  , fvWake           :: !Wake          -- ^ live unsteady near-wake (finite-core vortex loops)
    -- â”€â”€ Back wing pair (four-wing / two-pair ornithopters only) â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
  , fvBackStripsL    :: ![StripState]  -- ^ back-left wing strip solver memory
  , fvBackStripsR    :: ![StripState]  -- ^ back-right wing strip solver memory
  , fvBackPrevFlapL  :: !Double        -- ^ previous back-left flap angle [rad] (rate warm start)
  , fvBackPrevFlapR  :: !Double        -- ^ previous back-right flap angle [rad]
  } deriving stock (Eq, Show)

defaultFirmwareVehicleState :: FirmwareVehicleState
defaultFirmwareVehicleState = FirmwareVehicleState
  { fvTangent = Nothing
  , fvSolverSpec = defaultSolverSpec
  , fvStripCount = stripCount
  , fvAeroDetail = 2
  , fvWakeModel = 2
  , fvPrevDelta = zeroVec
  , fvFirmware = defaultFirmwareState
  , fvServoLeft = defaultServoState
  , fvServoRight = defaultServoState
  , fvLeftStrips = initialStrips
  , fvRightStrips = initialStrips
  , fvLeftStripForceMag = []
  , fvRightStripForceMag = []
  , fvLeftHingeTorqueNm = 0
  , fvRightHingeTorqueNm = 0
  , fvMotorCurrentA = 0
  , fvBatterySoc = 1.0
  , fvBatteryBoost = 1.0
  , fvPhaseEnvelope = defaultPhaseEnvelope
  , fvResponsePhase = defaultResponsePhase
  , fvFlapHz = 0
  , fvTailIncidenceDeg = -2.3
  , fvTailBendQ = 0
  , fvTailBendV = 0
  , fvTailFields = []
  , fvBodyFields = []
  , fvExternalForce = zeroVec
  , fvSolvedBodyRates = zeroVec
  , fvDriveTorques = (0,0)
  , fvRollBalance = replicate 8 0
  , fvMassFrame = Nothing
  , fvWingCamberBias = (0.0025,0.0025)
  , fvPreviousDifferenceTarget = Nothing
  , fvHangDelta = 0
  , fvHangDeltaRate = 0
  , fvPropulsion = ServoPropulsion
  , fvMotor = defaultMotorSpec
  , fvGearboxAmpDeg = gbxAmplitudeDeg defaultGearboxConfig
  , fvGearboxCentreDeg = gbxDihedralDeg defaultGearboxConfig
  , fvUnisonDihedralRad = radians (gbxDihedralDeg defaultGearboxConfig)
  , fvCrankPhase = 0
  , fvCrankRate = 0
  , fvElevonCantDeg = 32
  , fvElevonDifferentialDeg = 0
  , fvArticulated = False
  , fvFoldLeftRad = 0
  , fvFoldRightRad = 0
  , fvFoldSpringK = 0.15
  , fvFoldMaxDeg = 35
  , fvFoldEngageDeg = 0
  , fvWake = emptyWake
  , fvBackStripsL = initialStrips
  , fvBackStripsR = initialStrips
  , fvBackPrevFlapL = 0
  , fvBackPrevFlapR = 0
  }

-- Reconcile the solver's predicted pose with an authoritative host pose.
-- This legacy field telemetry is diagnostic only. There is no air-position
-- spring or bank reference in the aerodynamic force path.
transportAirfields :: Vec3 -> FirmwareVehicleState -> FirmwareVehicleState
transportAirfields rotation state =
  let rotate=transportVector (-1) rotation
      update s=let patch=stripPressureField s
               in s {stripPressureField=patch
                 {fieldDisplacement=zeroVec,fieldDirection=rotate(fieldDirection patch)}}
  in state {fvLeftStrips=map update(fvLeftStrips state),fvRightStrips=map update(fvRightStrips state)}

-- | One closed-loop timestep.
--
--   * @rc@       â€” CRSF radio channels (pilot input)
--   * @params@   â€” firmware mixer knobs (flight profile, servo speed, â€¦)
--   * @servo@    â€” servo selection (speed, stall torque)
--   * @battery@  â€” battery selection (voltage, resistance, capacity)
--   * @dt@       â€” timestep [s]
--   * @bodyVel@  â€” body velocity [m/s]
--   * @bodyRates@â€” body angular rates [rad/s]
--
-- Returns @(VehicleOutput, next state)@. @VehicleOutput@ carries the total
-- force/moment, total mechanical power, and the peak separation fraction.
stepFirmwareVehicle
  :: Bool -> RcChannels -> FirmwareParams -> ServoSpec -> BatterySpec -> WingModel
  -> Double -> Vec3 -> Vec3 -> Double
  -> FirmwareVehicleState
  -> (VehicleOutput, FirmwareVehicleState)
stepFirmwareVehicle coupled rc params servo battery model dt bodyVel bodyRates groundClearance =
  stepFirmwareVehicleWithInertia 0.008 coupled rc params servo battery model dt bodyVel bodyRates groundClearance

-- Host inertia is the dry, locked-wing roll inertia used by the rigid-body
-- integrator. Added air enters the coupled mass matrix, never the host tensor.
stepFirmwareVehicleWithInertia
  :: Double -> Bool -> RcChannels -> FirmwareParams -> ServoSpec -> BatterySpec -> WingModel
  -> Double -> Vec3 -> Vec3 -> Double -> FirmwareVehicleState
  -> (VehicleOutput, FirmwareVehicleState)
stepFirmwareVehicleWithInertia hostInertia coupled rc params servo battery model dt bodyVel bodyRates groundClearance =
  stepFirmwareVehicleWithMassInertia 0.05 hostInertia coupled rc params servo battery model dt bodyVel bodyRates groundClearance (Vec3 0 0 1)

stepFirmwareVehicleWithMassInertia
  :: Double -> Double -> Bool -> RcChannels -> FirmwareParams -> ServoSpec -> BatterySpec -> WingModel
  -> Double -> Vec3 -> Vec3 -> Double -> Vec3 -> FirmwareVehicleState
  -> (VehicleOutput, FirmwareVehicleState)
stepFirmwareVehicleWithMassInertia totalMass hostInertia coupled rc params servo battery model dt bodyVel bodyRates groundClearance bodyUp state
  | not (finite totalMass) || totalMass <= 2*referenceWingMassKg || not (finite hostInertia) || hostInertia <= 0 = (zeroOutput 2, state)
  | not (finite dt) || dt <= 0 || dt > 0.05 = (zeroOutput 1, state)
  | not (all finite (components bodyVel ++ components bodyRates ++
      [rcAileron rc, rcElevator rc, rcThrottle rc, rcRudder rc, rcArm rc, rcFreq rc, rcProfile rc, rcPhaseMod rc])) =
      (zeroOutput 2, state)
  | otherwise = case runSimulation transaction state of
      Left flag | dt > 1/7680 -> subdivide flag
                | otherwise -> (zeroOutput flag, state)
      Right result -> result
  where
    -- Sharp stall/feather transitions can make one implicit step non-convergent.
    -- Retry two smaller physical steps, including body recoil feedback; never
    -- silently accept an unconverged solve or commit only half of a step.
    subdivide flag =
      let half = dt/2
          run velocity rates = stepFirmwareVehicleWithMassInertia totalMass hostInertia coupled rc params servo battery model half velocity rates groundClearance bodyUp
          (a, middle) = run bodyVel bodyRates state
          (cgX,iy,iz) = maybe (0,0,0) id (fvMassFrame state)
          cg = Vec3 cgX 0 0
          momentCg = addVec (totalMomentNm a) (scaleVec (-1) (crossVec cg (fvExternalForce middle)))
          middleRates = Vec3 (x bodyRates + half*x (totalMomentNm a)/hostInertia)
            (y bodyRates + if iy>0 then half*y momentCg/iy else 0)
            (z bodyRates + if iz>0 then half*z momentCg/iz else 0)
          translation = case fvMassFrame state of
            Nothing -> zeroVec
            Just _ -> scaleVec half (addVec (scaleVec (1/totalMass) (totalForceN a)) (scaleVec (-9.81) bodyUp))
          middleVelocity = addVec translation (addVec bodyVel (crossVec (addVec bodyRates (scaleVec (-1) middleRates)) cg))
          (b, final) = run middleVelocity middleRates middle
          average u v = scaleVec 0.5 (addVec u v)
      in if outputFlags a /= 0 || outputFlags b /= 0 then (zeroOutput flag,state)
         else (b { totalForceN = average (totalForceN a) (totalForceN b)
                 , totalMomentNm = average (totalMomentNm a) (totalMomentNm b)
                 , totalMechanicalPowerW = 0.5*(totalMechanicalPowerW a+totalMechanicalPowerW b)
                 , maxSeparation = max (maxSeparation a) (maxSeparation b) },
              final {fvExternalForce=average (fvExternalForce middle) (fvExternalForce final)})
    transaction = do
      old <- getState
      let (output, next) = advanceFirmwareVehicle totalMass hostInertia coupled rc params servo battery model dt bodyVel bodyRates groundClearance bodyUp old
          values = components (totalForceN output) ++ components (totalMomentNm output) ++ components (fvExternalForce next) ++
            [totalMechanicalPowerW output, maxSeparation output, fvTailIncidenceDeg next, fvBatterySoc next, fvMotorCurrentA next,
             fvBatteryBoost next,
             fvLeftHingeTorqueNm next, fvRightHingeTorqueNm next,
             servoAngleDeg (fvServoLeft next), servoAngleDeg (fvServoRight next),
             servoRateDegPerSec (fvServoLeft next), servoRateDegPerSec (fvServoRight next),
             phaseEnvelope (fvPhaseEnvelope next), phaseCoverage (fvPhaseEnvelope next)] ++
            concatMap (\s -> [stripSeparation s,stripPreviousAlpha s,stripCamber s,
                    stripBendM s,stripBendSlope s,stripTwistAero s,
                    stripBendRateMS s,stripTwistRateRadS s,stripBendSlopeRate s,fieldLoad (stripPressureField s)]
                    ++ components (fieldDisplacement (stripPressureField s))
                    ++ components (fieldDirection (stripPressureField s))
                    ++ components (stripPosition s) ++ components (stripNormal s)
                    ++ components (stripLift s) ++ components (stripPressure s)
                    ++ components (stripDrag s) ++ components (stripMoment s)
                    ++ components (stripAirVelocity s) ++ components (stripWindDelta s)
                    ++ components (stripWakeVelocity s))
              (fvLeftStrips next ++ fvRightStrips next)
      if all finite values then putState next >> pure output else abort 2

finite :: Double -> Bool
finite value = not (isNaN value || isInfinite value)

components :: Vec3 -> [Double]
components (Vec3 a b c) = [a,b,c]

clamp :: Ord a => a -> a -> a -> a
clamp low high = max low . min high

-- | Four-wing (two wing-pair) ornithopter step. The FRONT pair runs the full
-- closed-loop servo vehicle (identical to 'stepFirmwareVehicleWithMassInertia'
-- with @frontModel@); the BACK pair is stepped kinematically from the SAME
-- mixer output at the firmware phase shift (a second physical oscillator, not a
-- re-shaped wave), using the SAME strip aerodynamics solver via
-- 'stepCoupledWing'. The back pair's mount angles and aft position live in
-- @backModel@ ('wsMount*' + 'wsMountX'), so its force/moment arrive with the
-- correct lever arm and are simply added to the front pair's output.
stepFirmwareVehicleQuad
  :: Double -> Double -> Bool -> RcChannels -> FirmwareParams -> ServoSpec -> BatterySpec -> WingModel -> WingModel
  -> Double -> Vec3 -> Vec3 -> Double -> Vec3 -> FirmwareVehicleState
  -> (VehicleOutput, FirmwareVehicleState)
stepFirmwareVehicleQuad totalMass hostInertia coupled rc params servo battery frontModel backModel dt bodyVel bodyRates groundClearance bodyUp state =
  let (mix, _) = computeServoMixer coupled rc params (fvFirmware state) dt
      (frontOut, s1) = stepFirmwareVehicleWithMassInertia totalMass hostInertia coupled rc params servo battery frontModel dt bodyVel bodyRates groundClearance bodyUp state
      (backOut, s2) = stepBackPair backModel mix dt bodyVel bodyRates groundClearance bodyUp s1
  in ( VehicleOutput
         (addVec (totalForceN frontOut) (totalForceN backOut))
         (addVec (totalMomentNm frontOut) (totalMomentNm backOut))
         (totalMechanicalPowerW frontOut + totalMechanicalPowerW backOut)
         (max (maxSeparation frontOut) (maxSeparation backOut))
         (if firstStalledElement frontOut >= 0 then firstStalledElement frontOut else firstStalledElement backOut)
         (outputFlags frontOut)
     , s2 )

-- | Kinematic step of the BACK wing pair from the mixer's phase-shifted back
-- commands. Prescribed flap angle + rate (the back servos are assumed to track;
-- the front pair owns the full servo-struggle feedback loop), full strip
-- aerodynamics, no additional body coupling beyond the summed force/moment.
stepBackPair :: WingModel -> MixerOutput -> Double -> Vec3 -> Vec3 -> Double -> Vec3
             -> FirmwareVehicleState -> (VehicleOutput, FirmwareVehicleState)
stepBackPair backModel mix dt bodyVel bodyRates groundClearance bodyUp state =
  let input = VehicleInput dt bodyVel bodyRates 0 0 0 0 groundClearance bodyUp
      flapL = radians (mixBackLeftFlapDevDeg mix)
      flapR = radians (mixBackRightFlapDevDeg mix)
      rateL = if dt > 0 then (flapL - fvBackPrevFlapL state) / dt else 0
      rateR = if dt > 0 then (flapR - fvBackPrevFlapR state) / dt else 0
      flapping = mixIsFlapping mix
      -- Back mount angles live in the back WingShape; no extra tuning incidence.
      (lResults, lNext) = stepCoupledWing flapping (-1) flapL rateL rateL rateL input backModel 0 (fvBackStripsL state)
      (rResults, rNext) = stepCoupledWing flapping 1 flapR rateR rateR rateR input backModel 0 (fvBackStripsR state)
      results = lResults ++ rResults
      force = foldr (addVec . resultForce) zeroVec results
      moment = foldr (addVec . resultMoment) zeroVec results
      power = sum (map resultPower results)
      separation = maximum (0 : map (stripSeparation . resultState) results)
      out = VehicleOutput force moment power separation (-1) 0
  in (out, state { fvBackStripsL = lNext, fvBackStripsR = rNext, fvBackPrevFlapL = flapL, fvBackPrevFlapR = flapR })

-- Both positive stroke coordinates raise the wing. The left hinge axis is -X.
-- Elastic deformation changes the surface geometry. It cannot discount the
-- external moment transmitted to the hinge; a dynamic spring would need its
-- own inertia and stored-energy state to account for that exchange.
hingeTorque :: Double -> [StripResult] -> Double
hingeTorque = hingeTorqueAt wingRootHeight

hingeTorqueAt :: Double -> Double -> [StripResult] -> Double
hingeTorqueAt height side = (* side) . sum . map (\r -> (x (resultMoment r) + height * y (resultForce r)))

-- | Rescale the anti-symmetric (roll/dihedral) circulation lift to its own
-- slope. The strip solver charges every strip's lift through the symmetric 3D
-- Helmbold slope, but the anti-symmetric channel (opposite circulation on the
-- two wings) has its mutual trailing-vortex downwash cancelled, so it responds
-- at the higher 'rollLiftSlope'. Decompose the two wings' lift at each span
-- station into mirror-symmetric and mirror-odd parts and rescale only the odd
-- part. This is Galilean-invariant because it acts on the NET lift, not on how
-- the flow was composed. Pressure and drag are untouched; only the lift force
-- and its lever moment change.
rescaleRollLift :: Double -> ([StripResult],[StripResult]) -> ([StripResult],[StripResult])
rescaleRollLift ratio (ls,rs) = (map fst pairs, map snd pairs)
  where
    pairs = zipWith split ls rs
    mirror (Vec3 fx fy fz) = Vec3 fx (-fy) fz
    framePos (pos,_,_,_,_,_) = pos
    gain = 0.5 * (ratio - 1)
    split l r =
      let lLift = resultLift l
          rLift = resultLift r
          lAnti = scaleVec gain (addVec lLift (scaleVec (-1) (mirror rLift)))
          rAnti = scaleVec gain (addVec rLift (scaleVec (-1) (mirror lLift)))
          posL = framePos (resultFrame l)
          posR = framePos (resultFrame r)
      in ( l { resultForce = addVec (resultForce l) lAnti
             , resultMoment = addVec (resultMoment l) (crossVec posL lAnti) }
         , r { resultForce = addVec (resultForce r) rAnti
             , resultMoment = addVec (resultMoment r) (crossVec posR rAnti) } )


-- | Aerodynamic torque on the articulated hand wing (outboard of the wrist)
-- about the wrist X (roll) axis, from the solved strip forces. Positive =
-- tip-up = opposes the downward fold. Mirrors the host renderer's `Torque`
-- lambda (force magnitude times spanwise lever arm from the wrist).
handWingAeroTorqueUp :: Double -> [StripResult] -> Double
handWingAeroTorqueUp spanM results =
  sum [ (fraction - wristFoldFraction) * spanM * magnitude (resultForce r)
      | (i, r) <- zip [0 :: Int ..] results
      , let fraction = (fromIntegral i + 0.5) / fromIntegral stripCount
      , fraction > wristFoldFraction ]

-- | Advance the articulated wrist fold as a spring-lay equilibrium. The hand
-- wing (outboard of the wrist) rests on a torsional spring whose rest position
-- follows the flap (deepest on the downstroke); the aerodynamic load on the
-- hand wing lifts it back toward straight, so the settled fold is the spring
-- rest minus the aero deflection. First-order relaxation (the same pattern as
-- 'stripSpringLoad') gives the "lays on the spring" feel rather than a rigid
-- linkage snap. All fold angles are radians (droop positive).
stepArticulatedFold
  :: Double    -- ^ dt [s]
  -> Double    -- ^ current flap angle [deg] (downstroke negative)
  -> Double    -- ^ current fold [rad]
  -> Double    -- ^ hand-wing aero torque, tip-up [NÂ·m]
  -> Double    -- ^ torsional spring stiffness [NÂ·m/rad]
  -> Double    -- ^ max fold [deg]
  -> Double    -- ^ engagement flap angle [deg], negated (fold begins at flapDeg = -engageDeg)
  -> Double    -- ^ relaxation time constant [s]
  -> Double    -- ^ next fold [rad]
stepArticulatedFold dt flapDeg foldNow aeroTorqueUp springK maxFoldDeg engageDeg tau =
  let strokeDepthDeg = 40  -- reference stroke amplitude for the rest linkage
      restFoldRad = radians maxFoldDeg * clamp 0 1 ((-flapDeg - engageDeg) / strokeDepthDeg)
      aeroFoldRad = aeroTorqueUp / max 1e-6 springK
      equilibriumRad = clamp 0 (radians maxFoldDeg) (restFoldRad - aeroFoldRad)
      relax = 1 - exp (-dt / max 1e-6 tau)
  in foldNow + relax * (equilibriumRad - foldNow)

-- | Unison stroke-centre backdrive (gearbox only). In a gearbox ornithopter the
-- two wings are on ONE crank, so they can only move in unison: the motor holds
-- the crank centre at the flight-desk dihedral, and the SUMMED aerodynamic
-- hinge torque of both wings backdrives that centre. Upright flight produces
-- net lift â†’ positive summed hinge torque â†’ the wings settle into DIHEDRAL
-- (up); inverted flight (negative lift) settles them into ANHEDRAL (down).
-- First-order spring-lay, the same pattern as the articulated wrist fold:
-- rest = the flight-desk centre, deflection = compliance Ã— summed hinge torque,
-- clamped so the centre cannot fold through the fuselage.
unisonBackdriveComplianceRadPerNm :: Double
unisonBackdriveComplianceRadPerNm = 0.35   -- ~1 NÂ·m summed hinge torque â†’ ~20Â° deflection

unisonBackdriveMaxDeflDeg :: Double
unisonBackdriveMaxDeflDeg = 30

unisonBackdriveTau :: Double
unisonBackdriveTau = 0.08

stepUnisonDihedral
  :: Double    -- ^ dt [s]
  -> Double    -- ^ summed hinge torque (leftHinge + rightHinge) [NÂ·m], + = wings pushed up (dihedral)
  -> Double    -- ^ current unison dihedral [rad]
  -> Double    -- ^ rest dihedral [rad] (flight-desk stroke centre)
  -> Double    -- ^ next unison dihedral [rad]
stepUnisonDihedral dt hingeSum dihedralNow restRad =
  let maxDeflRad = radians unisonBackdriveMaxDeflDeg
      aeroDefl = clamp (-maxDeflRad) maxDeflRad (hingeSum * unisonBackdriveComplianceRadPerNm)
      equilibrium = clamp (restRad - maxDeflRad) (restRad + maxDeflRad) (restRad + aeroDefl)
      relax = 1 - exp (-dt / max 1e-6 unisonBackdriveTau)
  in dihedralNow + relax * (equilibrium - dihedralNow)

-- | Dispatch the step to the correct propulsion path. The servo path is
-- untouched; the gearbox path is a genuinely different drive (one motor crank,
-- fixed amplitude/dihedral, tail-only control). 'ServoSpec' is ignored when the
-- propulsion type is a gearbox.
advanceFirmwareVehicle
  :: Double -> Double -> Bool -> RcChannels -> FirmwareParams -> ServoSpec -> BatterySpec -> WingModel
  -> Double -> Vec3 -> Vec3 -> Double -> Vec3 -> FirmwareVehicleState -> (VehicleOutput, FirmwareVehicleState)
advanceFirmwareVehicle totalMass hostInertia coupled rc params servo battery model dt bodyVel bodyRates groundClearance bodyUp state
  | fvPropulsion state == GearboxPropulsion =
      advanceGearboxVehicle totalMass hostInertia coupled rc params battery model dt bodyVel bodyRates groundClearance bodyUp state
  | otherwise =
      advanceServoVehicle totalMass hostInertia coupled rc params servo battery model dt bodyVel bodyRates groundClearance bodyUp state

advanceServoVehicle
  :: Double -> Double -> Bool -> RcChannels -> FirmwareParams -> ServoSpec -> BatterySpec -> WingModel
  -> Double -> Vec3 -> Vec3 -> Double -> Vec3 -> FirmwareVehicleState -> (VehicleOutput, FirmwareVehicleState)
advanceServoVehicle totalMass hostInertia coupled rc params servo battery model dt bodyVel bodyRates groundClearance bodyUp state
  | otherwise =
      let -- 1. Firmware mixer: RC â†’ wing servo commands (flap deviation deg).
          -- Real mass frame from the host (CG x, dry pitch/yaw inertia).
          -- Without one (test fixtures), fall back to CG at the origin and
          -- the host roll inertia for pitch/yaw â€” still the full spatial
          -- solve, never a decoupled legacy fixture.
          (cgX,pitchInertia,yawInertia) = maybe (0,hostInertia,hostInertia) id (fvMassFrame state)
          cg = Vec3 cgX 0 0
          -- Anti-symmetric lift slope ratio (roll/dihedral channel) for this
          -- planform: the factor by which the strip solver's roll lift is
          -- rescaled to use the downwash-free anti-symmetric slope.
          rollRatio = rollLiftSlopeRatio (shapeAspectRatio (wmWing model))
          -- Body orientation is the root coordinate; both shoulders articulate
          -- relative to it. There is no additional wing-plane/fuselage pendulum
          -- coordinate. Body, tail and wings share the spatial mass matrix;
          -- actuator recoil reaches the body through the shoulder coupling.
          -- The obsolete hang state remains zero for ABI compatibility.
          -- Wing rotational inertia about the flap hinge, derived from the
          -- model's actual planform: structural mass + entrained-air added mass
          -- (âˆ ÏÂ·chordÂ²). Shared by the servo (rate acceleration) and the
          -- inertial body recoil (Newton's 3rd law).
          wingMass = referenceWingMassKg
          wingInertia = wmFlapInertiaWet model
          originVelocity rates = addVec bodyVel (crossVec (addVec bodyRates (scaleVec (-1) rates)) cg)
          (mix, nextFw) = computeServoMixer coupled rc params (fvFirmware state) dt
          -- Real vertical mount angle: a direct wing incidence (nose-up +) about
          -- the span axis, applied to every strip's geometric twist. Distinct from
          -- the flap-stroke-centre (dihedral) trim that shifts the stroke centre.
          mountIncidence = radians (fwVerticalMountIncidenceDeg params)

          dryWingInertia = wmFlapInertiaDry model
          -- Relative hinge coordinates require full locked inertia on the body
          -- diagonal: E = Ib*p^2/2 + Iw*((l-p)^2+(r+p)^2)/2 (plus rotor energy).
          -- Off-diagonal recoil terms do not replace the wing diagonal terms.
          lockedInertia = hostInertia + 2 * (wingInertia - dryWingInertia)
          currentA = fvMotorCurrentA state
          -- LiPo burst reservoir: the servo may exceed the continuous C-rating
          -- only momentarily; each pause between strokes refills the burst a bit.
          contA = batteryCRating battery * batteryCapacityAh battery
          burstA = max contA (batteryBurstCRating battery * batteryCapacityAh battery)
          overdrawA = max 0 (currentA - contA)
          boostTauDown = 0.08   -- a hard punch empties the burst in ~80 ms
          boostTauUp = 0.30     -- a few inter-stroke pauses refill it
          boostNext = if overdrawA > 0
            then max 0 (fvBatteryBoost state - (overdrawA / max 0.01 (burstA - contA)) * dt / boostTauDown)
            else min 1 (fvBatteryBoost state + dt / boostTauUp)
          liveBattery = battery { batteryStateOfCharge = fvBatterySoc state }
          voltage = batteryVoltageUnderLoadBoost liveBattery currentA (fvBatteryBoost state)
          oldL = fvServoLeft state
          oldR = fvServoRight state
          angleL = radians (servoAngleDeg oldL)
          angleR = radians (servoAngleDeg oldR)
          oldRates = Vec3 (x bodyRates) (radians (servoRateDegPerSec oldL)) (radians (servoRateDegPerSec oldR))
          differenceTarget = radians ((mixRightFlapDevDeg mix-mixLeftFlapDevDeg mix)/2)
          differenceRate = maybe 0 (\previous -> (differenceTarget-previous)/dt) (fvPreviousDifferenceTarget state)
          -- The servo torque must be a CONSISTENT function of the trial flap
          -- rate (implicit coupling): the reference tracker sees the trial
          -- angle at the end of the step, so the Newton solve can converge to
          -- the equilibrium where the wing and the counter-rotating body
          -- track the command together. The old explicit torque (from the
          -- previous servo state) lagged one step and slammed the light
          -- fuselage with stall torque â€” the runaway roll spin.
          motorTorques l r aeroLoad =
            let atEnd angle old rate=old
                  {servoAngleDeg=(angle+dt*rate)*180/pi,servoRateDegPerSec=rate*180/pi}
                differenceInertia=max 0 (wingInertia-2*wingInertia*wingInertia/lockedInertia)
            in servoPairDriveTorqueWithRate servo battery voltage dt differenceRate
                 (mixLeftFlapDevDeg mix,mixRightFlapDevDeg mix)
                 (y aeroLoad,z aeroLoad)
                 (wingInertia,differenceInertia) (atEnd angleL oldL l,atEnd angleR oldR r) (l,r)
          -- No static weight support: the wings lift the aircraft ONLY through
          -- the air they move (circulation, rotational, LEV, pressure, added
          -- mass). Gravity is carried by the vehicle mass budget in the
          -- spatial solve; the aileron differential rolls the bird through
          -- the wings' own tilted aerodynamic forces.
          (camberBiasL,camberBiasR)=fvWingCamberBias state
          -- Build the wake field ONCE per step: ONE batched Biot-Savart pass
          -- over the vortex loops covers BOTH wing strip sets AND the single
          -- tail sample (previously three separate loop scans per step).
          (leftWound, rightWound, tailWakeVelocity) =
            injectWakeForModel (fvWakeModel state) (fvWake state) (fvLeftStrips state) (fvRightStrips state)
              (Vec3 (if isManta then mantaTailRootX else tailRootX) 0 0)
          leftSystem = prepareWingSystem (mixIsFlapping mix) (-1) angleL (y oldRates) input
            model mountIncidence camberBiasL (fvFoldLeftRad state) (fvAeroDetail state)
            leftWound
          rightSystem = prepareWingSystem (mixIsFlapping mix) 1 angleR (z oldRates) input
            model mountIncidence camberBiasR (fvFoldRightRad state) (fvAeroDetail state)
            rightWound
          (vbL,vtL) = wingInitialRates leftSystem
          (vbR,vtR) = wingInitialRates rightSystem
          prevDelta = fvPrevDelta state
          initial = [x oldRates,y oldRates,z oldRates,vbL,vtL,vbR,vtR,y bodyRates,z bodyRates,x prevDelta,y prevDelta,z prevDelta]
          trial [p,l,r,bL,tL,bR,tR,q,s,dvx,dvy,dvz] =
            let motion = Vec3 p q s
                common = 0.5 * (l + r)
                deltaVelocity = addVec (Vec3 dvx dvy dvz) (crossVec (addVec bodyRates (scaleVec (-1) motion)) cg)
            in (wingTrialMotion leftSystem motion deltaVelocity l common (bL,tL), wingTrialMotion rightSystem motion deltaVelocity r common (bR,tR))
          trial _ = error "coupled coordinate count"
          cgVelocity = addVec bodyVel (crossVec bodyRates cg)
          oldSpatial = components cgVelocity ++ components bodyRates ++ [y oldRates,z oldRates]
          (baseSpatialMass,baseSpatialBias,spatialGravity) = spatialSystem model totalMass cgX
            (hostInertia,pitchInertia,yawInertia) airDensity (angleL,angleR) oldSpatial (scaleVec (-9.81) bodyUp)
          (tailMass,tailBias) = if fixedFan
            then tailFluidInertia cgX airDensity (radians tailIncidence) oldSpatial
            else (matZero 8 8,replicate 8 0)
          spatialMass=matAdd baseSpatialMass tailMass
          spatialBias=zipWith (+) baseSpatialBias tailBias
          -- Rigid fuselage: the roll row carries the whole bird; the body and
          -- tail see the body's own angular rates (no separate hang DOF).
          wingPlaneMass = spatialMass
          aeroAt candidateBodyRates deltaVelocity (ls,rs) =
            let (ls',rs') = rescaleRollLift rollRatio (ls,rs)
                fuselageRates = candidateBodyRates
                (bodyF,bodyM) = bodyLoadsAt fuselageRates deltaVelocity
                tailPanels = panelsAt fuselageRates deltaVelocity
                tailF = foldr (addVec . fst) zeroVec tailPanels
                tailM = foldr (addVec . snd) zeroVec tailPanels
                wingF = foldr (addVec . resultForce) zeroVec (ls'++rs')
                wingsM = foldr (addVec . resultMoment) zeroVec (ls'++rs')
                fuseM = addVec bodyM tailM
                forceAt = addVec wingF (addVec bodyF tailF)
                torqueAt = Vec3 (sum (zipWith (\l r -> x (resultMoment l) + x (resultMoment r)) ls' rs')
                                + x tailM + x bodyM)
                            (hingeTorqueAt (wsRootHeightM (wmWing model)) (-1) ls') (hingeTorqueAt (wsRootHeightM (wmWing model)) 1 rs')
                jointLoad = addVec torqueAt (Vec3 0 (spatialGravity!!6) (spatialGravity!!7))
            in (jointLoad,forceAt,wingsM,fuseM)
          (aero0,_,_,_) = aeroAt bodyRates zeroVec (trial initial)
          residual coordinates@[p,l,r,bL,tL,bR,tR,q,s,dvx,dvy,dvz] =
            let (ls,rs)=trial coordinates
                (aero,forceAt,wingsM,fuseM)=aeroAt (Vec3 p q s) (Vec3 dvx dvy dvz) (ls,rs)
                -- Rigid roll: the full aero roll moment (wings + body + tail)
                -- acts on the one roll DOF; gravity acts at the CG through
                -- the spatial mass matrix. No pendulum couple is invented.
                cgShift = scaleVec (-1) (crossVec cg forceAt)
                momentCg=Vec3 (x wingsM + x fuseM)
                              (y wingsM + y fuseM + y cgShift)
                              (z wingsM + z fuseM + z cgShift)
                drag load rate=servoBackdriveTorque servo battery voltage load rate
                (driveL,driveR)=motorTorques l r aero
                constrained angle rate err=rate-max ((-radians 80-angle)/dt) (min ((radians 80-angle)/dt) (rate-err))
                (ebL,etL)=wingElasticResidual leftSystem (bL,tL) ls
                (ebR,etR)=wingElasticResidual rightSystem (bR,tR) rs
                spatialDelta = [dvx,dvy,dvz,p-x bodyRates,q-y bodyRates,s-z bodyRates,l-y oldRates,r-z oldRates]
                applied = components forceAt
                  ++ (x momentCg : [y momentCg, z momentCg])
                  ++ [hingeTorqueAt (wsRootHeightM (wmWing model)) (-1) ls+driveL+drag (y aero0) l,hingeTorqueAt (wsRootHeightM (wmWing model)) 1 rs+driveR+drag (z aero0) r]
                net = zipWith (-) (zipWith (+) applied spatialGravity) spatialBias
                spatialImpulse = zipWith (-) (multiply wingPlaneMass spatialDelta) (map (*dt) net)
                e = zipWith (/) spatialImpulse [matIndex wingPlaneMass i i | i<-[0..7]]
            in [e!!3,constrained angleL l (e!!6),constrained angleR r (e!!7),ebL,etL,ebR,etR,e!!4,e!!5,e!!0,e!!1,e!!2]
          residual _ = error "coupled coordinate count"
          solved = solveImplicitSystemCached (fvSolverSpec state) (fvTangent state) residual initial
          coordinatesNext = case solved of Just (values,_) -> values; Nothing -> replicate 12 (0/0)
          ratesNext = case coordinatesNext of p:l:r:_ -> Vec3 p l r; _ -> error "coupled coordinate count"
          bodyRatesNext = Vec3 (x ratesNext) (coordinatesNext!!7) (coordinatesNext!!8)
          velocityDeltaNext = Vec3 (coordinatesNext!!9) (coordinatesNext!!10) (coordinatesNext!!11)
          makeServo angle rate = ServoState ((angle+dt*rate)*180/pi) (rate*180/pi)
          nextServoL = makeServo angleL (y ratesNext)
          nextServoR = makeServo angleR (z ratesNext)

          -- 2b. ONDAS A-injection: golden-angle phase-envelope strobe at reversal.
          prevPhase = oscPhase (fwOscillator (fvFirmware state))
          limiar = limiarFromFerocities (mixStrokeFerL mix) (mixReturnFerL mix)
          reversal = mixIsFlapping mix
                     && detectReversal prevPhase (mixPhase mix) limiar
          -- Signed servo tracking error (commanded flap deviation vs. actual
          -- servo angle): its magnitude feeds the phase-envelope strobe below,
          -- its signed value feeds the read-only response-phase diagnostic.
          signedTrackErr = mixLeftFlapDevDeg mix - servoAngleDeg nextServoL
          trackErr = abs signedTrackErr
          peNext = if reversal then phaseStrobe trackErr (fvPhaseEnvelope state)
                                else fvPhaseEnvelope state

          -- 2c. Read-only response-phase diagnostic. It estimates the servo's
          -- response lag vs. its flap command but writes NO controller output:
          -- physical resonance is EMERGENT from the wing's elastic spring model
          -- (Structure/Vehicle), never injected as a phase-lock/phase-advance
          -- demand on the oscillator.
          omega = oscCadence (fwOscillator nextFw)
          nextResponsePhase =
            stepResponsePhase (mixLeftFlapDevDeg mix) (servoAngleDeg nextServoL)
                              (oscPhase (fwOscillator nextFw)) omega dt
                              (fvResponsePhase state)

          -- 3. Actual flap deviation â†’ wing physics.
          -- No stick commands enter the wing strip solver: roll and pitch
          -- emerge implicitly from the dihedral differential and the tail
          -- incidence the servos actually reach.
          input = VehicleInput dt bodyVel bodyRates 0 0 0 0 groundClearance bodyUp
          (leftRaw,rightRaw) = trial coordinatesNext
          (leftResults,leftNext) = wingCommit leftSystem leftRaw
          (rightResults,rightNext) = wingCommit rightSystem rightRaw
          wingResults = leftResults ++ rightResults

          -- 4. Generalized torque conjugate to each wing's flap coordinate.
          leftHinge = hingeTorqueAt (wsRootHeightM (wmWing model)) (-1) leftResults
          rightHinge = hingeTorqueAt (wsRootHeightM (wmWing model)) 1 rightResults

          -- 4b. Articulated wrist fold: spring-lay equilibrium between the
          -- hand-wing aero load and the wrist torsional spring. The rest fold
          -- follows the actual flap (deepest on the downstroke); aero lifts the
          -- hand wing back toward straight. Solved AFTER the wing physics so it
          -- uses the folded geometry's own forces (one-step lagged, relaxed).
          spanM = wsSpanM (wmWing model)
          foldTau = 0.06
          nextFoldL = if fvArticulated state
            then stepArticulatedFold dt (servoAngleDeg nextServoL) (fvFoldLeftRad state)
                   (handWingAeroTorqueUp spanM leftResults) (fvFoldSpringK state) (fvFoldMaxDeg state) (fvFoldEngageDeg state) foldTau
            else 0
          nextFoldR = if fvArticulated state
            then stepArticulatedFold dt (servoAngleDeg nextServoR) (fvFoldRightRad state)
                   (handWingAeroTorqueUp spanM rightResults) (fvFoldSpringK state) (fvFoldMaxDeg state) (fvFoldEngageDeg state) foldTau
            else 0

          -- 5. Assemble full-vehicle forces (wings + body drag + tail).
          --    Every control moment is a force acting at a physical lever arm.
          --    Tail flow includes body angular velocity, providing aerodynamic
          --    pitch/yaw damping instead of an artificial attitude torque.
          rudderNorm = (mixRudderUs mix - 1500) / 500
          wingForce = foldr (addVec . resultForce) zeroVec wingResults
          -- Body parasitic drag area (CdA). The reference kestrel body is a
          -- 0.42 m Ã— 0.03 m Ã— 0.03 m streamlined fuselage: frontal area ~9e-4 mÂ²
          -- at Cd â‰ˆ 0.44 gives CdA â‰ˆ 4e-4 mÂ². The old 0.011 mÂ² (~27Ã— too high)
          -- made the body alone eat a third of the bird's weight at 7 m/s.
          -- Fuselage aft-body = lifting body + vertical stabiliser: the part
          -- of the body BEHIND the CG is a rigid, low-aspect-ratio lifting
          -- surface (see 'bodyLiftPolar'). Two fixed panels share the aft
          -- centre of pressure ('fuselageAftArm') and the SAME rigid-panel
          -- polar as the tail ('panelSurface') â€” NOT the wing's flapping /
          -- aeroelastic strip solver, because the body geometry is fixed (no
          -- membrane camber, no spar, no LEV). Side panel (normal Â±y) = lift
          -- in YAW plus the crossflow pressure drag that weathervanes the nose
          -- into the wind. Top panel (normal +z) = lift in PITCH; its aft CP
          -- yields a nose-down (restoring) moment, so it is pitch-stabilising.
          --
          -- FUTURE (annotated, not modelled): wing-induced flow blockage â€” the
          -- wings shadow the body/tail at some bank and flap-phase angles, so
          -- the body's dynamic pressure should scale by a direction-dependent
          -- shadow factor (a function of the wing strips' instantaneous
          -- silhouette against the body). That silhouette is not tracked here;
          -- until then the body sees the freestream everywhere, a small
          -- over-estimate of body drag/lift when the wing is in front.
          isManta = wmName model == "aether-manta"
          bodyLoadsAt rates deltaVelocity
            | isManta =
                let fields = mantaBodyLoads (addVec deltaVelocity (originVelocity rates)) rates
                in (foldr (addVec . tailFieldForce) zeroVec fields,
                    foldr (addVec . tfMoment) zeroVec fields)
            | otherwise =
                let velocity = addVec deltaVelocity (originVelocity rates)
                    drag = scaleVec (-0.5*airDensity*0.0004*magnitude velocity) velocity
                    flow = addVec velocity (crossVec rates fuselageAftArm)
                    sidePolar = if fixedFan then kestrelSidePolar else bodyLiftPolar
                    (sx,sy) = panelSurface sidePolar fuselageAftArea 0 (x flow) (y flow)
                    (tx,tz) = panelSurface bodyLiftPolar fuselageAftArea 0 (x flow) (z flow)
                    panelsForce = Vec3 (sx+tx) sy tz
                in (addVec drag panelsForce,crossVec fuselageAftArm panelsForce)
          -- Legacy non-Kestrel inverted-V approximation. Each panel sees
          -- its own local flow and produces force at its own arm; the resulting
          -- pitch/yaw coupling is geometric, not an added torque. The cant sets
          -- the yaw/pitch split: a steeper V (32Â°) trades some pitch authority
          -- for the vertical tail area that damps yaw â€” the nose's side-to-side
          -- sway is resisted by the tail's lateral lift and crossflow. Its
          -- offset force also contributes roll and can oppose wing roll.
          cant = radians 32
          -- FIXED-TAIL DOCTRINE: the tail is a passive stabiliser rigid with
          -- the fuselage â€” its incidence is the mounting trim ONLY. The
          -- PITCH stick never actuates the tail: it shifts the WINGS' common
          -- flap-stroke centre (dihedral/anhedral, see Firmware.hs), and the
          -- pitch moment emerges implicitly from the wing forces at their
          -- real lever arms.
          tailMount = profTailElevatorAngleDeg (fwProfile params)
          fixedFan = wmName model `elem` ["kestrel", "kestrel-light"]
          -- Four-wing ornithopters (dune / dune-back) have NO tail surface: the
          -- tapered abdomen is the tail. The tail-elevator trim must therefore
          -- be inert for these models (previously the legacy inverted-V tail
          -- panel was silently applied and the tail angle changed their flight).
          noTail = wmName model `elem` ["dune", "dune-back"]
          tailIncidence = tailMount
          -- Tunable tail authority: 1.0 = full tail; <1 softens the tail's pitch
          -- damping + static stability together, so a downstroke pitches the
          -- bird more visibly (test knob; adjust to taste).
          tailAeroScale = 0.7
          -- The flexible tail is an aeroelastic oscillator: its own lift feeds
          -- the bend load, so a flutter transient (negative aerodynamic
          -- damping) could grow the tip deflection without bound and trip the
          -- host's sanity gate. Clamp the modal coordinate to a physical
          -- bound (a tail cannot whip past its own length) so a divergence
          -- saturates instead of poisoning the whole vehicle step.
          tailBendQ0 = clamp (-0.5*mantaTailFlexLen) (0.5*mantaTailFlexLen) (fvTailBendQ state)
          tailBendV0 = clamp (-40) 40 (fvTailBendV state)
          -- The fixed tail samples the SAME one-step-lagged wake as the wings,
          -- at its root â€” so it feels the wing's disturbed air while staying
          -- passive (trim incidence only). Sampled once per step (in the
          -- combined batch above) and held constant through the implicit
          -- solve, like the per-strip wake field.
          tailPanel panelBodyRates deltaVelocity side =
            let -- Legacy tail geometry retains its fixed arm and panel
                -- area (0.85 m arm, 0.0242 mÂ² panel); it is part of the bird,
                -- not scaled per planform.
                arm = Vec3 (-0.85) (side * 0.12) (-0.12 * tan cant)
                normal = Vec3 0 (side * sin cant) (cos cant)
                flow = addVec (addVec deltaVelocity (addVec (originVelocity panelBodyRates) (crossVec panelBodyRates arm))) (scaleVec (-1) tailWakeVelocity)
                normalFlow = y flow * y normal + z flow * z normal
                -- Ruddervator deflection is a rotation about the spanwise hinge,
                -- i.e. a *direct* change of panel incidence (no sin/cos here).
                -- The projection onto body yaw/pitch axes is already done by the
                -- panel normal below; folding sin(cant)/cos(cant) into the
                -- incidence double-projects and throttles the rudder by sinÂ²(cant).
                incidence = radians (tailIncidence
                                      - side * 30 * rudderNorm)
                (fx, fn) = tailSurface 0.0242 incidence (x flow) normalFlow
                panelForce = addVec (Vec3 fx 0 0) (scaleVec fn normal)
            in (panelForce, crossVec arm panelForce)
          fanAt rates deltaVelocity = kestrelTailLoads tailIncidence (addVec (addVec deltaVelocity (originVelocity rates)) (scaleVec (-1) tailWakeVelocity)) rates
          -- The flexible tail's deflected geometry only depends on the step's
          -- clamped (q, v) and the elevator trim â€” build it once per step and
          -- let every Newton residual evaluation run the cheap flow-only path.
          mantaTailStatic = if isManta && finite tailBendQ0 && finite tailBendV0
            then Just (mantaFlexibleTailStatic tailBendQ0 tailBendV0 tailIncidence)
            else Nothing
          mantaFanAt rates deltaVelocity = case mantaTailStatic of
            Just st -> fst (mantaFlexibleTailFields st (addVec (addVec deltaVelocity (originVelocity rates)) (scaleVec (-1) tailWakeVelocity)) rates)
            Nothing -> mantaTailLoads tailIncidence (addVec (addVec deltaVelocity (originVelocity rates)) (scaleVec (-1) tailWakeVelocity)) rates
          panelsAt rates deltaVelocity
            | noTail    = []
            | fixedFan  = [(scaleVec tailAeroScale (tailFieldForce f), scaleVec tailAeroScale (tfMoment f)) | f <- fanAt rates deltaVelocity]
            | isManta   = [(scaleVec tailAeroScale (tailFieldForce f), scaleVec tailAeroScale (tfMoment f)) | f <- mantaFanAt rates deltaVelocity]
            | otherwise = [(scaleVec tailAeroScale f, scaleVec tailAeroScale m) | (f,m) <- map (tailPanel rates deltaVelocity) [-1,1]]
          -- Include the tail in the same implicit roll solve as the wings.
          -- Holding its damping at the old rate can reverse roll too far when
          -- the small fuselage inertia is exposed during a wing transition.
          -- Physically flexible manta tail at the converged body state: the
          -- per-patch force fields (body wrench + F5 arrows) and the
          -- generalized bending load that whips the tail's first bend mode.
          (mantaTailFields, mantaTailGenForce) =
            if not isManta then ([], 0)
            else case mantaTailStatic of
              Just st -> mantaFlexibleTailFields st
                           (addVec (addVec velocityDeltaNext (originVelocity bodyRatesNext)) (scaleVec (-1) tailWakeVelocity)) bodyRatesNext
              Nothing -> (mantaTailLoads tailIncidence
                            (addVec (addVec velocityDeltaNext (originVelocity bodyRatesNext)) (scaleVec (-1) tailWakeVelocity)) bodyRatesNext, 0)
          (_,_,_,_,tailBendK,tailBendMass,tailBendDamping) = mantaTailFlexTable
          (tailBendQNext, tailBendVNext) =
            let (qn, vn) = stepElasticMode dt tailBendMass tailBendK tailBendDamping mantaTailGenForce tailBendQ0 tailBendV0
            in (clamp (-0.5*mantaTailFlexLen) (0.5*mantaTailFlexLen) qn, clamp (-40) 40 vn)
          panels = if isManta then [(tailFieldForce f,tfMoment f) | f <- mantaTailFields]
                   else panelsAt bodyRatesNext velocityDeltaNext
          tailForce = foldr (addVec . fst) zeroVec panels
          (bodyForce,_) = bodyLoadsAt bodyRatesNext velocityDeltaNext
          externalForce = addVec wingForce (addVec bodyForce tailForce)
          -- The spatial solve carries the full mass matrix (dry + added air)
          -- and true gravity. The force handed to the host is the solved
          -- inertial acceleration of the TOTAL mass plus its weight: the host
          -- integrates its dry mass and receives the complete exchange â€” no
          -- separate support/recoil correction exists any more.
          force = addVec (scaleVec (totalMass/dt) velocityDeltaNext) (scaleVec (totalMass*9.81) bodyUp)
          -- Equivalent dry-host loads reproduce the solved spatial impulse.
          -- Fluid inertia, joint recoil and gyroscopic terms are already in
          -- that solve. Preserve the ABI's origin-to-CG shift convention by
          -- adding cg cross surfaceForce here; the host removes it once.
          -- The ROLL component drives the rigid wing plane + fuselage; the
          -- roll impulse is the solved spatial momentum â€” never added twice.
          -- hostInertia is already about the host CG, exactly as in the
          -- spatial system. A shoulder-height parallel-axis addition here
          -- amplifies the returned acceleration and breaks impulse matching.
          moment = addVec (Vec3 (hostInertia*(x bodyRatesNext-x bodyRates)/dt)
                                 (pitchInertia*(y bodyRatesNext-y bodyRates)/dt)
                                 (yawInertia*(z bodyRatesNext-z bodyRates)/dt)) (crossVec cg externalForce)

          separations = map (stripSeparation . resultState) wingResults
          maximumSeparation = maximum (0 : separations)
          power = sum (map resultPower wingResults)

          -- Charge the actual motor torque, including acceleration and reversal,
          -- rather than only the aerodynamic hinge load. The 5 A stall-current
          -- assumption remains provisional until measured servo data is supplied.
          (aeroNext,_,auditWingMoment,auditBodyMoment) = aeroAt bodyRatesNext velocityDeltaNext (leftResults,rightResults)
          auditDelta = components velocityDeltaNext ++ components (addVec bodyRatesNext (scaleVec (-1) bodyRates))
                       ++ [y ratesNext-y oldRates,z ratesNext-z oldRates]
          auditParts = zipWith (*) [matIndex spatialMass 3 j | j<-[0..7]] (map (/dt) auditDelta)
          (torqueL,torqueR) = motorTorques (y ratesNext) (z ratesNext) aeroNext
          motorPower = max 0 (torqueL*y ratesNext) + max 0 (torqueR*z ratesNext)
          torqueCurrent = (abs torqueL + abs torqueR) / max 0.01 (servoNominalTorqueNm servo / 5)
          motorCurrent = if voltage <= 0 then 0
                         else max torqueCurrent (motorPower / (0.70 * voltage))
          socDrop = motorCurrent * dt / (3600 * max 0.01 (batteryCapacityAh battery))
          nextSoc = max 0 (fvBatterySoc state - socDrop)

          nextState = state
            { fvTangent = case solved of Just (_,tangent) -> tangent; Nothing -> Nothing
            , fvPrevDelta = velocityDeltaNext
            , fvFirmware = nextFw
            , fvServoLeft = nextServoL
            , fvServoRight = nextServoR
            , fvFoldLeftRad = nextFoldL
            , fvFoldRightRad = nextFoldR
            , fvLeftStrips = leftNext
            , fvRightStrips = rightNext
            , fvLeftStripForceMag = map (magnitude . resultForce) leftResults
            , fvRightStripForceMag = map (magnitude . resultForce) rightResults
            , fvLeftHingeTorqueNm = leftHinge
            , fvRightHingeTorqueNm = rightHinge
            , fvMotorCurrentA = motorCurrent
            , fvBatterySoc = nextSoc
            , fvBatteryBoost = boostNext
            , fvPhaseEnvelope = peNext
            , fvResponsePhase = nextResponsePhase
            , fvFlapHz = mixFlapHz mix
            , fvTailIncidenceDeg = tailIncidence
            , fvTailBendQ = tailBendQNext
            , fvTailBendV = tailBendVNext
            , fvTailFields = if fixedFan then fanAt bodyRatesNext velocityDeltaNext
                             else if isManta then mantaTailFields
                             else []
            , fvBodyFields = if isManta then mantaBodyLoads (addVec velocityDeltaNext (originVelocity bodyRatesNext)) bodyRatesNext else []
            , fvExternalForce = externalForce
            , fvSolvedBodyRates = bodyRatesNext
            , fvDriveTorques = (torqueL,torqueR)
            , fvRollBalance = [x auditWingMoment+x auditBodyMoment,spatialGravity!!3,spatialBias!!3,
                               auditParts!!3,auditParts!!6+auditParts!!7,
                               sum [auditParts!!i | i<-[0,1,2,4,5]],torqueL,torqueR]
            , fvPreviousDifferenceTarget = Just differenceTarget
            , fvHangDelta = 0
            , fvHangDeltaRate = 0
            , fvWake = advanceVehicleWakeForModel (fvWakeModel state) model dt (originVelocity bodyRatesNext) bodyRatesNext
                         (wsSpanM (wmWing model)) (fvWake state) leftResults rightResults
            }

          output = VehicleOutput force moment power maximumSeparation (-1) 0
      in (output, nextState)

-- â”€â”€ Gearbox propulsion â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
--
-- A single motor/gearbox spins a crank that flaps BOTH wings on a fixed
-- linkage: identical flap angle and rate, no wing differential, amplitude and
-- dihedral fixed at the flight desk. Control reaches the aircraft through the
-- tail surfaces only (common elevon incidence = pitch, elevon differential =
-- roll, rudder = yaw). The crank is advanced explicitly against the summed
-- wing resistance reflected through the crank gear ratio (work-conserving);
-- the body/elastic DOFs are solved implicitly with the flap motion pinned.
advanceGearboxVehicle
  :: Double -> Double -> Bool -> RcChannels -> FirmwareParams -> BatterySpec -> WingModel
  -> Double -> Vec3 -> Vec3 -> Double -> Vec3 -> FirmwareVehicleState -> (VehicleOutput, FirmwareVehicleState)
advanceGearboxVehicle totalMass hostInertia coupled rc params battery model dt bodyVel bodyRates groundClearance bodyUp state
  | otherwise =
      let (cgX,pitchInertia,yawInertia) = maybe (0,hostInertia,hostInertia) id (fvMassFrame state)
          cg = Vec3 cgX 0 0
          rollRatio = rollLiftSlopeRatio (shapeAspectRatio (wmWing model))
          mountIncidence = radians (fwVerticalMountIncidenceDeg params)
          originVelocity rates = addVec bodyVel (crossVec (addVec bodyRates (scaleVec (-1) rates)) cg)
          (mix, nextFw) = computeGearboxMixer coupled rc params (fvFirmware state) dt

          -- Crank/motor: one motor drives both wings. Cadence command from the
          -- mixer; the crank spin-up toward that cadence is a first-order lag
          -- (the motor holds the cadence against the wing load, which shows up
          -- in the motor current and the dihedral backdrive rather than jitter).
          motor = fvMotor state
          ampRad = radians (fvGearboxAmpDeg state)
          centreRad = radians (fvGearboxCentreDeg state)
          oldCrankRate = fvCrankRate state
          oldCrankPhase = fvCrankPhase state
          currentA = fvMotorCurrentA state
          voltage = batteryVoltageUnderLoadBoost battery currentA (fvBatteryBoost state)
          contA = batteryCRating battery * batteryCapacityAh battery
          burstA = max contA (batteryBurstCRating battery * batteryCapacityAh battery)
          overdrawA = max 0 (currentA - contA)
          boostTauDown = 0.08
          boostTauUp = 0.30
          boostNext = if overdrawA > 0 then max 0 (fvBatteryBoost state - dt / boostTauDown)
                                       else min 1 (fvBatteryBoost state + dt / boostTauUp)
          omegaCmd = 2 * pi * gbFlapHz mix
          -- Crank cadence: first-order spin-up toward the throttle-commanded
          -- cadence. The throttle sets the flap frequency, NOT the no-load speed:
          -- the previous torque-speed line referenced the no-load speed (~29 Hz)
          -- so the crank wound up unloaded and drove the flap velocity to ~110 rad/s,
          -- blowing the aero forces past the sanity cap. The motor holds the cadence
          -- against the wing load; that resistance is charged to the DIHEDRAL
          -- backdrive (below) and the motor current â€” not to cadence jitter, which
          -- would make an instantaneous work-conserving load term stall/restart the
          -- crank every stroke.
          crankSpinTau = 0.08
          nextCrankRate = oldCrankRate + (1 - exp (-dt / crankSpinTau)) * (omegaCmd - oldCrankRate)
          nextCrankPhase = oldCrankPhase + nextCrankRate * dt

          -- Kinematic flap (both wings identical, no position servo). The
          -- stroke centre is the unison-dihedral backdrive DOF: the fixed
          -- flight-desk centre, pushed into dihedral/anhedral by the summed
          -- aero hinge torque of BOTH wings (spring-lay, one-step lagged).
          unisonDihedralRad = fvUnisonDihedralRad state
          flapAngle = unisonDihedralRad + ampRad * sin nextCrankPhase
          flapRate = ampRad * nextCrankRate * cos nextCrankPhase
          oldFlapRate = ampRad * oldCrankRate * cos oldCrankPhase

          input = VehicleInput dt bodyVel bodyRates 0 0 0 0 groundClearance bodyUp
          (camberBiasL,camberBiasR) = fvWingCamberBias state
          (leftWound, rightWound, tailWakeVelocity) =
            injectWakeForModel (fvWakeModel state) (fvWake state) (fvLeftStrips state) (fvRightStrips state)
              (Vec3 (-0.85) 0 0)
          leftSystem = prepareWingSystem (gbIsFlapping mix) (-1) flapAngle flapRate input
                         model mountIncidence camberBiasL (fvFoldLeftRad state) (fvAeroDetail state)
                         leftWound
          rightSystem = prepareWingSystem (gbIsFlapping mix) 1 flapAngle flapRate input
                          model mountIncidence camberBiasR (fvFoldRightRad state) (fvAeroDetail state)
                          rightWound
          (vbL,vtL) = wingInitialRates leftSystem
          (vbR,vtR) = wingInitialRates rightSystem
          prevDelta = fvPrevDelta state
          initial = [x bodyRates, oldFlapRate, oldFlapRate, vbL, vtL, vbR, vtR, y bodyRates, z bodyRates, x prevDelta, y prevDelta, z prevDelta]
          trial [p,l,r,bL,tL,bR,tR,q,s,dvx,dvy,dvz] =
            let motion = Vec3 p q s
                deltaVelocity = addVec (Vec3 dvx dvy dvz) (crossVec (addVec bodyRates (scaleVec (-1) motion)) cg)
            in (wingTrialMotion leftSystem motion deltaVelocity flapRate flapRate (bL,tL)
               ,wingTrialMotion rightSystem motion deltaVelocity flapRate flapRate (bR,tR))
          trial _ = error "gearbox coordinate count"
          cgVelocity = addVec bodyVel (crossVec bodyRates cg)
          oldSpatial = components cgVelocity ++ components bodyRates ++ [oldFlapRate, oldFlapRate]
          (baseSpatialMass,baseSpatialBias,spatialGravity) = spatialSystem model totalMass cgX
            (hostInertia,pitchInertia,yawInertia) airDensity (flapAngle,flapAngle) oldSpatial (scaleVec (-9.81) bodyUp)
          tailMount = profTailElevatorAngleDeg (fwProfile params)
          (tailMass,tailBias) = tailFluidInertia cgX airDensity (radians tailMount) oldSpatial
          spatialMass = matAdd baseSpatialMass tailMass
          spatialBias = zipWith (+) baseSpatialBias tailBias
          wingPlaneMass = spatialMass

          -- Tail-only control: common elevon incidence (pitch), elevon
          -- differential (roll), rudder differential (yaw). The inverted-V
          -- ruddervator geometry supplies the geometric pitch/yaw/roll
          -- coupling (proverse/adverse via the cant angle).
          cant = radians (fvElevonCantDeg state)
          elevatorNorm = crsfToNorm (rcElevator rc)
          aileronNorm = crsfToNorm (rcAileron rc)
          rudderNorm = crsfToNorm (rcRudder rc)
          pitchDefl = elevatorNorm * profElevatorScale (fwProfile params) * 0.01 * 30
          rollDefl = aileronNorm * profAileronScale (fwProfile params) * 0.01 * 30
          yawDefl = rudderNorm * profRudderAmplitudeDiff (fwProfile params) * 0.01 * 30
          -- Pitch: pulling the elevator (nose-up) must drive the tail MORE
          -- downward. A more-positive incidence gives an UPWARD tail force
          -- (nose-down), so the stick term is NEGATIVE.
          gearboxTailIncidence = tailMount - pitchDefl
          elevonDifferential = rollDefl + yawDefl

          bodyLoadsAt rates deltaVelocity =
            let velocity = addVec deltaVelocity (originVelocity rates)
                drag = scaleVec (-0.5 * airDensity * 0.0004 * magnitude velocity) velocity
                flow = addVec velocity (crossVec rates fuselageAftArm)
                (sx,sy) = panelSurface kestrelSidePolar fuselageAftArea 0 (x flow) (y flow)
                (tx,tz) = panelSurface bodyLiftPolar fuselageAftArea 0 (x flow) (z flow)
                panelsForce = Vec3 (sx+tx) sy tz
            in (addVec drag panelsForce, crossVec fuselageAftArm panelsForce)
          -- One rigid ruddervator panel, decomposed into the lift/pressure/drag
          -- split the F5 force view draws. The total force is IDENTICAL to
          -- 'tailSurface' (chord + normal); it is only kept separate so the F5
          -- view shows a real lift/pressure/drag breakdown per patch.
          ruddervatorField area incidence arm normal flow =
            let chordVelocity = x flow
                normalVelocity = dot3 flow normal
                speed = magnitude flow
                alpha = atan2 (sin (incidence + atan2 (-normalVelocity) chordVelocity))
                              (cos (incidence + atan2 (-normalVelocity) chordVelocity))
                aspect = 0.48*0.48/(2*area)
                t = max 0 (min 1 ((abs alpha - radians 13)/radians 7))
                separation = t*t*(3-2*t)
                attached = max (-1.9) (min 1.9 (finiteWingLiftSlope aspect*alpha))
                cl = (1-separation)*attached
                cd = surfaceSkinCd + inducedDragCoefficient aspect cl
                q = 0.5*airDensity*area*speed*speed
                u = chordVelocity/max 1e-9 speed
                w = normalVelocity/max 1e-9 speed
                nx = -sin incidence
                nz = cos incidence
                p = surfacePressure area (nx*chordVelocity + nz*normalVelocity)
                chordDir = Vec3 1 0 0
                lift = addVec (scaleVec (q*cl*(-w)) chordDir) (scaleVec (q*cl*u) normal)
                drag = addVec (scaleVec (-q*cd*u) chordDir) (scaleVec (-q*cd*w) normal)
                pressure = addVec (scaleVec (p*nx) chordDir) (scaleVec (p*nz) normal)
                force = addVec lift (addVec pressure drag)
            in TailField arm normal flow lift pressure drag (crossVec arm force)
          -- Real ornithopter tail: the FORWARD 50% is a fixed stabiliser
          -- (passive, trim incidence only), the AFT 50% is the split-elevon
          -- control surface (trim + pitch, +/- differential). Both ride the
          -- same inverted-V cant axis; the long rear elevon carries the
          -- pitch/roll/yaw authority.
          -- Ruddervator wake sampling: the (actuated) tail still feels the
          -- wing's one-step-lagged wake at its mean arm (sampled in the
          -- combined batch above), subtracted uniformly.
          gearboxSideFields panelBodyRates deltaVelocity side =
            let normal = Vec3 0 (side * sin cant) (cos cant)
                flowAt arm = addVec (addVec deltaVelocity (addVec (originVelocity panelBodyRates) (crossVec panelBodyRates arm))) (scaleVec (-1) tailWakeVelocity)
                stabArm = Vec3 (-0.72) (side * 0.09) (-0.09 * tan cant)
                stabField = ruddervatorField 0.0121 (radians tailMount) stabArm normal (flowAt stabArm)
                elevArm = Vec3 (-0.98) (side * 0.15) (-0.15 * tan cant)
                elevField = ruddervatorField 0.0121 (radians (gearboxTailIncidence - side * elevonDifferential)) elevArm normal (flowAt elevArm)
            in [stabField, elevField]
          gearboxTailFields rates deltaVelocity = concatMap (gearboxSideFields rates deltaVelocity) [-1,1]
          panelsAt rates deltaVelocity = [(tailFieldForce f, tfMoment f) | f <- gearboxTailFields rates deltaVelocity]
          aeroAt candidateBodyRates deltaVelocity (ls,rs) =
            let (ls',rs') = rescaleRollLift rollRatio (ls,rs)
                (bodyF,bodyM) = bodyLoadsAt candidateBodyRates deltaVelocity
                tailPanels = panelsAt candidateBodyRates deltaVelocity
                tailF = foldr (addVec . fst) zeroVec tailPanels
                tailM = foldr (addVec . snd) zeroVec tailPanels
                wingF = foldr (addVec . resultForce) zeroVec (ls'++rs')
                wingsM = foldr (addVec . resultMoment) zeroVec (ls'++rs')
                fuseM = addVec bodyM tailM
                forceAt = addVec wingF (addVec bodyF tailF)
                hingeL = hingeTorqueAt (wsRootHeightM (wmWing model)) (-1) ls'
                hingeR = hingeTorqueAt (wsRootHeightM (wmWing model)) 1 rs'
            in (forceAt, wingsM, fuseM, hingeL, hingeR)
          residual coordinates@[p,l,r,bL,tL,bR,tR,q,s,dvx,dvy,dvz] =
            let (ls,rs) = trial coordinates
                (forceAt,wingsM,fuseM,_,_) = aeroAt (Vec3 p q s) (Vec3 dvx dvy dvz) (ls,rs)
                cgShift = scaleVec (-1) (crossVec cg forceAt)
                momentCg = Vec3 (x wingsM + x fuseM)
                                (y wingsM + y fuseM + y cgShift)
                                (z wingsM + z fuseM + z cgShift)
                (ebL,etL) = wingElasticResidual leftSystem (bL,tL) ls
                (ebR,etR) = wingElasticResidual rightSystem (bR,tR) rs
                spatialDelta = [dvx,dvy,dvz,p-x bodyRates,q-y bodyRates,s-z bodyRates,l-oldFlapRate,r-oldFlapRate]
                applied = components forceAt ++ (x momentCg : [y momentCg, z momentCg]) ++ [0,0]
                net = zipWith (-) (zipWith (+) applied spatialGravity) spatialBias
                spatialImpulse = zipWith (-) (multiply wingPlaneMass spatialDelta) (map (*dt) net)
                e = zipWith (/) spatialImpulse [matIndex wingPlaneMass i i | i<-[0..7]]
            in [e!!3, l - flapRate, r - flapRate, ebL, etL, ebR, etR, e!!4, e!!5, e!!0, e!!1, e!!2]
          residual _ = error "gearbox residual count"
          solved = solveImplicitSystemCached (fvSolverSpec state) (fvTangent state) residual initial
          coordinatesNext = case solved of Just (values,_) -> values; Nothing -> replicate 12 (0/0)
          bodyRatesNext = Vec3 (coordinatesNext!!0) (coordinatesNext!!7) (coordinatesNext!!8)
          velocityDeltaNext = Vec3 (coordinatesNext!!9) (coordinatesNext!!10) (coordinatesNext!!11)

          (leftRaw,rightRaw) = trial coordinatesNext
          (leftResults,leftNext) = wingCommit leftSystem leftRaw
          (rightResults,rightNext) = wingCommit rightSystem rightRaw
          wingResults = leftResults ++ rightResults
          leftHinge = hingeTorqueAt (wsRootHeightM (wmWing model)) (-1) leftResults
          rightHinge = hingeTorqueAt (wsRootHeightM (wmWing model)) 1 rightResults

          -- Articulated wrist fold (gearbox + articulation): same spring-lay
          -- equilibrium as the servo path, driven by the crank flap angle.
          foldSpanM = wsSpanM (wmWing model)
          nextFoldL = if fvArticulated state
            then stepArticulatedFold dt flapDeg (fvFoldLeftRad state)
                   (handWingAeroTorqueUp foldSpanM leftResults) (fvFoldSpringK state) (fvFoldMaxDeg state) (fvFoldEngageDeg state) 0.06
            else 0
          nextFoldR = if fvArticulated state
            then stepArticulatedFold dt flapDeg (fvFoldRightRad state)
                   (handWingAeroTorqueUp foldSpanM rightResults) (fvFoldSpringK state) (fvFoldMaxDeg state) (fvFoldEngageDeg state) 0.06
            else 0

          -- Unison stroke-centre backdrive: the summed aero hinge torque of both
          -- wings pushes the crank centre into dihedral (upright lift) or
          -- anhedral (inverted / negative lift). Spring-lay, one-step lagged.
          nextUnisonDihedral = stepUnisonDihedral dt (leftHinge + rightHinge) unisonDihedralRad centreRad

          panels = panelsAt bodyRatesNext velocityDeltaNext
          tailForce = foldr (addVec . fst) zeroVec panels
          (bodyForce,_) = bodyLoadsAt bodyRatesNext velocityDeltaNext
          wingForce = foldr (addVec . resultForce) zeroVec wingResults
          externalForce = addVec wingForce (addVec bodyForce tailForce)
          force = addVec (scaleVec (totalMass/dt) velocityDeltaNext) (scaleVec (totalMass*9.81) bodyUp)
          moment = addVec (Vec3 (hostInertia*(x bodyRatesNext-x bodyRates)/dt)
                                 (pitchInertia*(y bodyRatesNext-y bodyRates)/dt)
                                 (yawInertia*(z bodyRatesNext-z bodyRates)/dt)) (crossVec cg externalForce)
          separations = map (stripSeparation . resultState) wingResults
          maximumSeparation = maximum (0 : separations)
          power = sum (map resultPower wingResults)

          -- Motor current from the demanded crank torque (reflected hinge load).
          gearNext = ampRad * cos nextCrankPhase
          tauCrank = (leftHinge + rightHinge) * gearNext
          motorCurrent = if voltage <= 0 then 0
                         else motorCurrentForTorque motor voltage tauCrank
          socDrop = motorCurrent * dt / (3600 * max 0.01 (batteryCapacityAh battery))
          nextSoc = max 0 (fvBatterySoc state - socDrop)
          flapDeg = flapAngle * 180 / pi
          flapRateDeg = flapRate * 180 / pi

          nextState = state
            { fvTangent = case solved of Just (_,tangent) -> tangent; Nothing -> Nothing
            , fvPrevDelta = velocityDeltaNext
            , fvFirmware = nextFw
            , fvServoLeft = ServoState flapDeg flapRateDeg
            , fvServoRight = ServoState flapDeg flapRateDeg
            , fvUnisonDihedralRad = nextUnisonDihedral
            , fvFoldLeftRad = nextFoldL
            , fvFoldRightRad = nextFoldR
            , fvLeftStrips = leftNext
            , fvRightStrips = rightNext
            , fvLeftStripForceMag = map (magnitude . resultForce) leftResults
            , fvRightStripForceMag = map (magnitude . resultForce) rightResults
            , fvLeftHingeTorqueNm = leftHinge
            , fvRightHingeTorqueNm = rightHinge
            , fvMotorCurrentA = motorCurrent
            , fvBatterySoc = nextSoc
            , fvBatteryBoost = boostNext
            , fvFlapHz = gbFlapHz mix
            , fvTailIncidenceDeg = gearboxTailIncidence
            , fvElevonDifferentialDeg = elevonDifferential
            , fvTailFields = gearboxTailFields bodyRatesNext velocityDeltaNext
            , fvExternalForce = externalForce
            , fvSolvedBodyRates = bodyRatesNext
            , fvDriveTorques = (tauCrank, tauCrank)
            , fvCrankPhase = nextCrankPhase
            , fvCrankRate = nextCrankRate
            , fvWake = advanceVehicleWakeForModel (fvWakeModel state) model dt (originVelocity bodyRatesNext) bodyRatesNext
                         (wsSpanM (wmWing model)) (fvWake state) leftResults rightResults
            }

          output = VehicleOutput force moment power maximumSeparation (-1) 0
      in (output, nextState)

zeroOutput :: Int -> VehicleOutput
zeroOutput flags = VehicleOutput zeroVec zeroVec 0 0 (-1) flags

-- | Coefficients of a rigid lifting-panel polar. This is the SAME abstraction
-- the wing's chord strips reduce to when the geometry is fixed and aeroelastic
-- state is frozen: a surface with a lift curve (perpendicular to local flow)
-- and a drag polar (opposing it), both charged at the panel's own lever arm so
-- every moment is a real force Ã— arm â€” never an added torque. The wing's
-- flapping/aeroelastic 'stepStrip' is the general case (16 strips + membrane
-- camber + LEV/rotational lift); a rigid tail or body panel is the degenerate
-- case (one strip, frozen shape) and only needs this slender-body polar.
data PanelPolar = PanelPolar
  { ppClSlope     :: Double -- ^ sin(2Î±) lift-curve amplitude (â‰ˆ1.1 flat plate, â‰ˆ0.45 round body)
  , ppCdProfile   :: Double -- ^ profile / skin-friction drag
  , ppCdInducedK  :: Double -- ^ drag-due-to-lift factor (multiplies clÂ²)
  , ppCdPressureK :: Double -- ^ crossflow pressure-drag factor (multiplies sinÂ²Î±)
  }

-- | Rigid lifting-panel force. Returns @(chordForce, normalForce)@ for a panel
-- of area @area@ at incidence @incidence@ seeing chordwise flow @chordVelocity@
-- and normal flow @normalVelocity@. cl = clSlopeÂ·sin(2Î±); cd = profile +
-- inducedÂ·clÂ² + pressureÂ·sinÂ²Î±. The pressure term is REAL drag â€” charged as
-- drag (opposing flow), never folded into the lift, so a passive surface
-- cannot create energy.
panelSurface :: PanelPolar -> Double -> Double -> Double -> Double -> (Double, Double)
panelSurface polar area incidence chordVelocity normalVelocity =
  let speed = sqrt (chordVelocity * chordVelocity + normalVelocity * normalVelocity)
      alpha = incidence + atan2 (-normalVelocity) chordVelocity
      cl = ppClSlope polar * sin (2 * alpha)
      cd = ppCdProfile polar + ppCdInducedK polar * cl * cl + ppCdPressureK polar * sin alpha * sin alpha
      q = 0.5 * airDensity * area * speed * speed
      u = chordVelocity / max 1.0e-9 speed
      w = normalVelocity / max 1.0e-9 speed
  in (q * (-cd * u - cl * w), q * (-cd * w + cl * u))

tailSurface :: Double -> Double -> Double -> Double -> (Double, Double)
tailSurface area = tailSurfaceForAspect (0.48*0.48/(2*area)) area

tailSurfaceForAspect :: Double -> Double -> Double -> Double -> Double -> (Double, Double)
tailSurfaceForAspect aspect area incidence chordVelocity normalVelocity =
  let speed = sqrt (chordVelocity*chordVelocity + normalVelocity*normalVelocity)
      alpha = atan2 (sin (incidence + atan2 (-normalVelocity) chordVelocity))
                    (cos (incidence + atan2 (-normalVelocity) chordVelocity))
      -- Static separation of a rigid panel. The wing additionally carries
      -- unsteady separation, elastic twist and camber states.
      t = max 0 (min 1 ((abs alpha-radians 13)/radians 7))
      separation = t*t*(3-2*t)
      -- Use the whole tail's aspect ratio, not the area of one quadrature
      -- patch, just as the wing uses its full span/area.
      attached = max (-1.9) (min 1.9 (finiteWingLiftSlope aspect*alpha))
      cl = (1-separation)*attached
      cd = surfaceSkinCd + inducedDragCoefficient aspect cl
      q = 0.5*airDensity*area*speed*speed
      u = chordVelocity/max 1e-9 speed
      w = normalVelocity/max 1e-9 speed
      nx = -sin incidence
      nz = cos incidence
      pressure = surfacePressure area (nx*chordVelocity+nz*normalVelocity)
  in (q*(-cd*u-cl*w)+pressure*nx, q*(-cd*w+cl*u)+pressure*nz)

-- Fixed Kestrel fan: same polygon, root and triangulation as the visible mesh.
-- Incidence is a mounting angle, not a pitch/throttle/yaw actuator. Body roll
-- rotates its negative lift into a lateral force in world space; no ruddervator
-- or additional yaw/roll torque is injected.
data TailField = TailField
  { tfPosition :: !Vec3, tfNormal :: !Vec3, tfVelocity :: !Vec3
  , tfLift :: !Vec3, tfPressure :: !Vec3, tfDrag :: !Vec3, tfMoment :: !Vec3
  } deriving (Eq, Show)

tailFieldForce :: TailField -> Vec3
tailFieldForce f = addVec (tfLift f) (addVec (tfPressure f) (tfDrag f))

dot3 :: Vec3 -> Vec3 -> Double
dot3 (Vec3 a b c) (Vec3 d e f) = a*d + b*e + c*f

-- | One quadrature patch of a lifting membrane. The shared @outline@ (the real
-- rotated polygon) and total @area@ set the finite-wing aspect ratio and the
-- quarter-chord circulation location; the per-patch @normal@ / @chordDir@ /
-- @position@ carry the local (possibly deflected) geometry, and @flowAt@ the
-- local flow (which may include a membrane deflection velocity). This is the
-- SAME polar as a rigid membrane patch, generalized so a flexible membrane is
-- many patches each with its own incidence and velocity.
-- 'MembraneStatic' carries every incidence-only quantity (edges, outline,
-- area, per-patch geometry), precomputed once by the caller, so a membrane
-- evaluate inside the implicit solve runs pure flow arithmetic instead of
-- re-rotating the polygon and re-deriving each patch normal for every Newton
-- residual evaluation (the dominant cost of the manta physics step).
data MembraneStatic = MembraneStatic
  { msEdges   :: [(Vec3, Vec3)]
    -- ^ closed polygon edge list (zip outline (tail outline ++ [head outline]))
  , msOutline :: [Vec3]
  , msArea    :: Double
  , msPatches :: [(Double, Vec3, Vec3, Vec3)]
    -- ^ (patchArea, local normal, local chord direction, quadrature position)
  , msCamber  :: Double
    -- ^ mean-line camber f/c (+ = cambered up / undercamber); 0 = flat plate
  , msReflex  :: Double
    -- ^ reflex trim 0..1 (0 = none, 1 = neutral pitching moment)
  }

membranePatchField :: MembraneStatic -> (Vec3 -> Vec3) -> (Double, Vec3, Vec3, Vec3) -> TailField
membranePatchField static flowAt (patchArea, normal, chordDir, position) =
  let edges = msEdges static
      outline = msOutline static
      area = msArea static
      camber = msCamber static
      reflex = msReflex static
      flow = flowAt position
      -- Broadside pressure acts at the area quadrature point. Attached
      -- circulation acts at the quarter chord of the local streamwise
      -- slice, not at that area's centroid. Locate that point on the real
      -- polygon, including sideways/reverse flow, and sample its velocity.
      pressureNormalSpeed = dot3 flow normal
      sliceFlow = addVec flow (scaleVec (-pressureNormalSpeed) normal)
      sliceSpeed = magnitude sliceFlow
      sliceTangent = if sliceSpeed>1e-9 then scaleVec (1/sliceSpeed) sliceFlow else chordDir
      sliceSpan = crossVec normal sliceTangent
      sliceY = dot3 position sliceSpan
      -- Strict min/max sweep over the polygon edges (no intermediate list):
      -- the chord extent of the whole outline at this patch's span slice.
      (cutLo, cutHi) = foldl' step (1/0, -1/0) edges
        where
          step (lo,hi) (a,b) =
            let ya = dot3 a sliceSpan
                dy = dot3 b sliceSpan - ya
            in if abs dy > 1e-12
               then let f = (sliceY-ya)/dy
                    in if f>=0 && f<=1
                       then let c = dot3 a sliceTangent + f*dot3 (addVec b (scaleVec (-1) a)) sliceTangent
                            in (min lo c, max hi c)
                       else (lo,hi)
               else (lo,hi)
      acX = if isInfinite cutLo then dot3 position sliceTangent else 0.75*cutHi+0.25*cutLo
      liftPosition = addVec position (scaleVec (acX-dot3 position sliceTangent) sliceTangent)
      liftFlow = flowAt liftPosition
      -- A finite fan is a lifting surface in ANY in-plane flow direction.
      -- Dropping body-Y velocity spuriously stalls/unloads it in a slip.
      -- Resolve flow against the physical surface, not the body XZ plane.
      normalSpeed = dot3 liftFlow normal
      tangentFlow = addVec liftFlow (scaleVec (-normalSpeed) normal)
      tangentSpeed = magnitude tangentFlow
      tangent = if tangentSpeed>1e-9 then scaleVec (1/tangentSpeed) tangentFlow else chordDir
      speed = magnitude liftFlow
      alpha = atan2 (-normalSpeed) tangentSpeed
      alphaEff = alpha - zeroLiftAngle camber
      -- Project the real polygon perpendicular to the in-plane flow.
      -- At zero sideslip this is the original span^2/area; at 90 degrees
      -- the finite fan's length becomes its aerodynamic span.
      spanDirection = crossVec normal tangent
      (spanLo, spanHi) = foldl' (\(lo,hi) p -> let s = dot3 spanDirection p in (min lo s, max hi s)) (1/0, -1/0) outline
      width = spanHi-spanLo
      aspect = width*width/area
      t = max 0 (min 1 ((abs alphaEff-radians 13)/radians 7))
      separation = t*t*(3-2*t)
      -- The compact fan has low aspect ratio in either flow direction.
      -- Use Helmbold's lifting-surface denominator, 2+sqrt(4+AR^2),
      -- instead of the higher-AR lifting-line approximation AR+2.
      -- The fan is a single membrane over a few carbon spars (no feather
      -- gaps, no holes) â€” treat it as the solid polygon it is: no
      -- efficiency discount. Compare against the independent AVL fan.
      fanSlope = finiteWingLiftSlope aspect * (aspect+2)/(2+sqrt(4+aspect*aspect))
      cl = (1-separation)*max (-1.9) (min 1.9 (fanSlope*alphaEff))
      q = 0.5*airDensity*patchArea*speed*speed
      lift = scaleVec (q*cl/max 1e-9 speed)
               (addVec (scaleVec tangentSpeed normal) (scaleVec (-normalSpeed) tangent))
      pressure = scaleVec (surfacePressure patchArea pressureNormalSpeed) normal
      induced = scaleVec (-0.5*airDensity*patchArea*speed*inducedDragCoefficient aspect cl) liftFlow
      skin = scaleVec (-0.5*airDensity*patchArea*magnitude flow*surfaceSkinCd) flow
      drag = addVec induced skin
      -- Preserve the ABI's area reference point and transmit the physical
      -- couple from the displaced circulation force. Moment is no longer
      -- just r_area cross totalForce. Wrench power includes this couple.
      -- Undercambered body: the cambered mean line adds a nose-down pitching
      -- couple Cm0 = -Ï€Â·f/cÂ·(1-reflex) about the span axis. Section Cm is
      -- positive nose-up; +Y rotates the nose DOWN here (body +x fwd, +z up),
      -- so negate the coefficient into the span axis. Flat surfaces (camber 0)
      -- contribute nothing and keep the legacy membrane wrench unchanged.
      chordLocal = if isInfinite cutLo then 0 else max 0 (cutHi - cutLo)
      camberMoment = scaleVec (-(sectionPitchMomentCoeff camber reflex) * q * chordLocal) spanDirection
      moment = addVec camberMoment
                 (addVec (crossVec position (addVec pressure skin))
                         (crossVec liftPosition (addVec lift induced)))
  in TailField position normal flow lift pressure drag moment

membraneStatic :: [(Double,Double)] -> Double -> [(Double,Double,Double)] -> Double -> Double -> Double -> MembraneStatic
membraneStatic outlinePts rootX samples incidenceDeg camber reflex =
  MembraneStatic edges outline area
    [ (patchArea, normal, chordDir, point px py) | (patchArea,px,py) <- samples ]
    camber reflex
  where
    incidence = radians incidenceDeg
    ci = cos incidence; si = sin incidence
    normal = Vec3 (-si) 0 ci
    chordDir = Vec3 ci 0 si
    area = sum [a | (a,_,_) <- samples]
    point px py = Vec3 (rootX+ci*(px-rootX)) py (si*(px-rootX))
    outline = [point px py | (px,py)<-outlinePts]
    edges = zip outline (drop 1 outline ++ take 1 outline)

-- | Per-patch membrane forces from an already-built static geometry. The
-- rigid-tail outline projection depends only on the (session-constant) mount
-- incidence, so it is memoised once and shared across every residual
-- evaluation of the implicit solve.
membraneLoadsFrom :: MembraneStatic -> Vec3 -> Vec3 -> [TailField]
membraneLoadsFrom static velocity rates =
  map (membranePatchField static flowAt) (msPatches static)
  where flowAt p = addVec velocity (crossVec rates p)

-- | Memoised rigid-membrane static, keyed on the outline/root/samples and the
-- mount incidence. The same bird recurs every step (and every Newton iteration),
-- so the outline projection runs once instead of per residual evaluation.
type MembraneKey = ([(Double,Double)], Double, [(Double,Double,Double)], Double)

{-# NOINLINE membraneCache #-}
membraneCache :: IORef [(MembraneKey, MembraneStatic)]
membraneCache = unsafePerformIO (newIORef [])

cachedMembraneStatic :: [(Double,Double)] -> Double -> [(Double,Double,Double)] -> Double -> MembraneStatic
cachedMembraneStatic outlinePts rootX samples incidenceDeg = unsafePerformIO $ do
  let key = (outlinePts, rootX, samples, incidenceDeg)
  cache <- readIORef membraneCache
  case lookup key cache of
    Just s -> pure s
    Nothing -> do
      let s = membraneStatic outlinePts rootX samples incidenceDeg 0 0
      atomicModifyIORef' membraneCache (\cs -> (take 8 ((key,s):cs), ()))
      pure s

-- Fixed Kestrel fan: same polygon, root and triangulation as the visible mesh.
kestrelTailLoads :: Double -> Vec3 -> Vec3 -> [TailField]
kestrelTailLoads incidenceDeg =
  membraneLoadsFrom (cachedMembraneStatic tailOutline tailRootX tailSamples incidenceDeg)

-- AetherManta lifting body (SVG "fuselage membrane"), a slight UNDERcambered
-- airfoil rather than a flat plate. Incidence is 0: the body is the reference
-- plane gliding at the bird's own angle of attack â€” the manta-ray glide, sized
-- exactly like the disc (0.0407 m2, AR ~1.05). The cambered mean line carries
-- a built-in lift at zero incidence (cl0 = fanSlopeÂ·2Â·f/c) and a nose-down
-- pitching couple, so the body planes like a real cambered surface.
-- The incidence-0 geometry is session-constant, so its static part is a shared
-- CAF; each evaluation is pure flow arithmetic.
mantaBodyCamber :: Double
mantaBodyCamber = 0.025

mantaBodyReflex :: Double
mantaBodyReflex = 0.0

mantaBodyStatic :: MembraneStatic
mantaBodyStatic = membraneStatic mantaBodyOutline mantaNoseX mantaBodySamples 0 mantaBodyCamber mantaBodyReflex

mantaBodyLoads :: Vec3 -> Vec3 -> [TailField]
mantaBodyLoads velocity rates =
  map (membranePatchField mantaBodyStatic flowAt) (msPatches mantaBodyStatic)
  where flowAt p = addVec velocity (crossVec rates p)

-- AetherManta tail membrane (SVG "tail membrane"), hinged flat at the tail base.
mantaTailLoads :: Double -> Vec3 -> Vec3 -> [TailField]
mantaTailLoads incidenceDeg =
  membraneLoadsFrom (cachedMembraneStatic mantaTailOutline mantaTailRootX mantaTailSamples incidenceDeg)

-- ---------------------------------------------------------------------------
-- AetherManta FLEXIBLE tail: a root-clamped Eulerâ€“Bernoulli cantilever that
-- bends out of plane under its own aerodynamic + inertial load. The first
-- bending mode is integrated as a modal oscillator (the same implicit midpoint
-- as the wing's bend/twist), so the tail is physically flexible â€” its local
-- incidence, force distribution and lever arms all change as it whips. The
-- rigid mantaTailLoads above is the frozen-shape limit (infinite stiffness).
-- ---------------------------------------------------------------------------

mantaTailFlexN :: Int
mantaTailFlexN = 32

mantaTailTipX :: Double
mantaTailTipX = minimum (map fst mantaTailOutline)

mantaTailFlexLen :: Double
mantaTailFlexLen = mantaTailRootX - mantaTailTipX

mantaTailFlexDr :: Double
mantaTailFlexDr = mantaTailFlexLen / fromIntegral mantaTailFlexN

-- Upper (sagittal) half-outline, root -> tip. mantaTailOutline is already the
-- full closed polygon, so its first half is the upper (positive-y) edge.
mantaTailUpperEdge :: [(Double,Double)]
mantaTailUpperEdge = take (length mantaTailOutline `div` 2 + 1) mantaTailOutline

-- Local membrane chord (full width) at planform x, interpolating the upper edge.
mantaTailChordAtX :: Double -> Double
mantaTailChordAtX x0 = 2 * upperY x0
  where
    upperY x = go mantaTailUpperEdge
      where
        go ((x1,y1):rest@((x2,y2):_))
          | x <= x1 && x >= x2 = y1 + (y2-y1)*(x-x1)/(x2-x1)
          | otherwise = go rest
        go _ = 0

-- | Bending stiffness @EI@ [NÂ·mÂ²] at a station of local chord @c@: a pure
-- foam membrane (no carbon spine). A flat plate bending out of plane has
-- EI âˆ chord (EÂ·tÂ³Â·c/12), so the tail is stiffest where it is widest and
-- tapers to (near) zero at the tip â€” the tip is the softest station and
-- whips, concentrating the deflection outboard instead of kinking at the root.
mantaTailBendEI :: Double -> Double
mantaTailBendEI chord = max 1.0e-6 (mantaTailFoamYoungs * mantaTailMembraneThickness^3 / 12 * max 0 chord)

mantaTailFoamYoungs :: Double
mantaTailFoamYoungs = 20e6       -- depron-like foam [Pa]
mantaTailMembraneThickness :: Double
mantaTailMembraneThickness = 2.5e-3 -- membrane thickness [m]
mantaTailArealDensity :: Double
mantaTailArealDensity = 0.04     -- kg/mÂ² (foam + film)
mantaTailDampingRatio :: Double
mantaTailDampingRatio = 0.04

mantaTailFlexStations :: [Double]
mantaTailFlexStations = [ (fromIntegral i + 0.5) * mantaTailFlexDr | i <- [0 .. mantaTailFlexN - 1] ]

mantaTailFlexChords :: [Double]
mantaTailFlexChords = [ mantaTailChordAtX (mantaTailRootX - s) | s <- mantaTailFlexStations ]

-- | Rate-independent bend table (mode shape, generalized mass/stiffness/
-- damping), precomputed once; the per-step solver reads only this.
mantaTailFlexTable :: (Double, [Double], [Double], [Double], Double, Double, Double)
mantaTailFlexTable = (mantaTailFlexDr, bendShape, slopeShape, weights, bendK, bendMass, damping)
  where
    areas = map (* mantaTailFlexDr) mantaTailFlexChords
    weights = map (/ max 1e-12 (sum areas)) areas
    stiffness = map mantaTailBendEI mantaTailFlexChords
    (unitBend, unitSlope) = integrateFlapBeam weights stiffness mantaTailFlexDr
    compliance = max 1e-12 (last unitBend)
    bendShape = map (/ compliance) unitBend
    slopeShape = map (/ compliance) unitSlope
    dotList a b = sum (zipWith (*) a b)
    bendK = dotList weights bendShape / compliance
    structMasses = map (* mantaTailArealDensity) areas
    airMasses = map (\c -> airDensity * pi * c * c * mantaTailFlexDr / 4) mantaTailFlexChords
    totalMasses = zipWith (+) structMasses airMasses
    bendMass = dotList totalMasses (map (\x -> x*x) bendShape)
    damping = 2 * mantaTailDampingRatio * sqrt (bendMass * bendK)

-- Linear interpolation over a monotonic grid, clamped at the ends.
interp1 :: [Double] -> [Double] -> Double -> Double
interp1 xs ys x
  | x <= head xs = head ys
  | x >= last xs = last ys
  | otherwise =
      let go ((x1,y1):rest@((x2,y2):_))
            | x <= x2 = y1 + (y2-y1)*(x-x1)/(x2-x1)
            | otherwise = go rest
          go _ = last ys
      in go (zip xs ys)

mantaTailFlexShapeAt :: Double -> Double
mantaTailFlexShapeAt s = interp1 (0 : mantaTailFlexStations) (0 : bendShape) s
  where (_, bendShape, _, _, _, _, _) = mantaTailFlexTable

mantaTailFlexSlopeAt :: Double -> Double
mantaTailFlexSlopeAt s = interp1 (0 : mantaTailFlexStations) (0 : slopeShape) s
  where (_, _, slopeShape, _, _, _, _) = mantaTailFlexTable

-- | Per-patch bend shape @(phi, dphi/ds)@ aligned with 'mantaTailSamples',
-- precomputed once so the per-step flexible solve is pure arithmetic.
mantaTailPatchFlex :: [(Double, Double)]
mantaTailPatchFlex =
  [ (mantaTailFlexShapeAt s, mantaTailFlexSlopeAt s)
  | (_, px, _) <- mantaTailSamples
  , let s = mantaTailRootX - px ]

-- | Per-step static geometry of the flexible tail: the deflected patch
-- positions, local normals/chord directions and bend-velocity offsets at the
-- step's clamped @(q, v)@. Constant during the implicit solve's residual
-- evaluations â€” the per-evaluation work is pure flow arithmetic (no sin/cos,
-- no outline re-projection). @q@ is the tip deflection [m], @v@ the tip rate.
data MantaTailStatic = MantaTailStatic
  { mtsMembrane :: MembraneStatic
  , mtsPatches  :: [(Double, Double, Vec3, Vec3, Vec3, Vec3)]
    -- ^ (phi, patchArea, deflected position, local normal, local chord, bend-velocity offset)
  , mtsNRoot    :: Vec3
  }

mantaFlexibleTailStatic :: Double -> Double -> Double -> MantaTailStatic
mantaFlexibleTailStatic q v incidenceDeg =
  MantaTailStatic
    { mtsMembrane = MembraneStatic edges outline area
        [ (patchArea, nLocal, chordLocal, positionDeflected)
        | (_, patchArea, positionDeflected, nLocal, chordLocal, _) <- perPatch ]
        0 0
    , mtsPatches = perPatch
    , mtsNRoot = nRoot
    }
  where
    alpha = radians incidenceDeg
    ci = cos alpha; si = sin alpha
    nRoot = Vec3 (-si) 0 ci
    area = sum [a | (a,_,_) <- mantaTailSamples]
    point px py = Vec3 (mantaTailRootX + ci*(px-mantaTailRootX)) py (si*(px-mantaTailRootX))
    outline = [point px py | (px,py) <- mantaTailOutline]
    edges = zip outline (drop 1 outline ++ take 1 outline)
    perPatch =
      [ (phi, patchArea, positionDeflected, nLocal, chordLocal, deflectVelocity)
      | ((patchArea, px, py), (phi, dphi)) <- zip mantaTailSamples mantaTailPatchFlex
      , let position = point px py
            -- Local bend: the spine deflects w = qÂ·Ï†(s) along the local normal
            -- and the section tilts by Î¸ = qÂ·Ï†'(s); the local surface incidence
            -- is therefore reduced (tip-up bend opposes the positive-incidence
            -- droop convention of the rigid membrane).
            theta = q * dphi
            w = q * phi
            alphaLocal = alpha - theta
            nLocal = Vec3 (-sin alphaLocal) 0 (cos alphaLocal)
            chordLocal = Vec3 (cos alphaLocal) 0 (sin alphaLocal)
            positionDeflected = addVec position (scaleVec w nLocal)
            deflectVelocity = scaleVec (v * phi) nLocal ]

-- | Per-evaluation flexible-tail solve: the shared per-step static geometry
-- plus the current body flow. Returns the per-patch force fields (for the body
-- wrench and the F5 diagnostic) and the generalized bending load projected
-- onto the first bend mode.
mantaFlexibleTailFields :: MantaTailStatic -> Vec3 -> Vec3 -> ([TailField], Double)
mantaFlexibleTailFields static velocity rates =
  (map fst results, sum (map snd results))
  where
    results =
      [ let flowAt p = addVec (addVec velocity (crossVec rates p)) deflectVelocity
            field = membranePatchField (mtsMembrane static) flowAt
                      (patchArea, nLocal, chordLocal, positionDeflected)
        in (field, phi * dot3 (tailFieldForce field) (mtsNRoot static))
      | (phi, patchArea, positionDeflected, nLocal, chordLocal, deflectVelocity) <- mtsPatches static ]

-- | Round lifting-body polar.
-- lift than a flat plate (its sides/top are curved, so the Kutta condition is
-- soft) but it still weathervanes through the crossflow pressure term. Lift
-- slope â‰ˆ0.45 is about half the flat plate, matching slender-body theory.
-- ppCdInducedK is halved in step with the wing span-efficiency calibration:
-- the rigid panels pay the same reduced cost-of-lift, so their aft-CP pitch
-- restoring force is not fought by its own circulation drag either.
bodyLiftPolar :: PanelPolar
bodyLiftPolar = PanelPolar 0.45 0.034 0.05 2.5

-- The aft-fuselage side panel (fixed geometry behind the CG). Its side force
-- is kept small for the same reason as the fan's: the body must not act like
-- a fin. Its force at fuselageAftArm gives a mild yaw-rate damping through
-- the crossflow pressure term without steering the nose into every sideslip.
-- WEATHER-VANE SOFTENED (0.15â†’0.07 lift slope, 1.20â†’0.55 crossflow pressure):
-- the original fin-like damping was so strong that full rudder (one wing
-- stopped, the other doubled) still produced only ~0.001 rad/s of yaw â€” the
-- bird was effectively glued to its heading and could not turn. Halving the
-- side panel's lateral response restores proportional yaw authority while the
-- remaining damping still resists gust weather-vaning.
kestrelSidePolar :: PanelPolar
kestrelSidePolar = bodyLiftPolar { ppClSlope = 0.15, ppCdPressureK = 1.20 }


-- â”€â”€ Live free-wake coupling â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
-- The wake (Wake.hs) is a finite-core Biot-Savart vortex system shed by bound-
-- circulation change. Its induced velocity enters the strip flow one step
-- lagged (explicit), and the wake is advanced each step from the just-solved
-- bound circulation. Galilean invariance is preserved because the induced
-- velocity is subtracted from the apparent wind as a genuine local air motion.

-- | Combine the left + right strips and the single tail sample into ONE
-- batched Biot-Savart pass, then split the results back out. Replaces the
-- previous three separate loop scans per step (left batch + right batch +
-- scalar tail); each probe's accumulation is independent, so the result is
-- bit-identical to the scalar 'wakeVelocity' path.
injectWakeKernelCombined :: Wake -> [StripState] -> [StripState] -> Vec3
                         -> ([StripState], [StripState], Vec3)
injectWakeKernelCombined wake left right tailPoint =
  let strips = left ++ right
      vs = wakeVelocityBatch wake (map stripPosition strips ++ [tailPoint])
      wound = zipWith (\s v -> s { stripWakeVelocity = v }) strips vs
      (leftWound, rightWound) = splitAt (length left) wound
      tailV = vs !! length strips
  in (leftWound, rightWound, tailV)

-- | Wake-induced velocity injection honoring the free-wake fidelity tier.
-- Full runs the batched Biot-Savart kernel; coarse/off skip it and leave the
-- strips' induced velocity at zero â€” the near-wake downwash collapses to the
-- finite-wing polar already carried in induced drag.
injectWakeForModel :: Int -> Wake -> [StripState] -> [StripState] -> Vec3
                  -> ([StripState], [StripState], Vec3)
injectWakeForModel model wake left right tailPoint
 | model < 2  = (zeroed left, zeroed right, zeroVec)
 | otherwise  = injectWakeKernelCombined wake left right tailPoint
 where zeroed = map (\s -> s { stripWakeVelocity = zeroVec })

-- | Bound circulation per strip, signed so both wings shed consistent spanwise
-- vorticity: Î“ = ClÂ·VÂ·c/2 with Cl the stored Wagner circulatory coefficient,
-- signed by the side (right = +Y span = +, left = âˆ’Y span = âˆ’). The shed loop
-- sits at the trailing edge (AC is at âˆ’Â¼c, TE at âˆ’c, both aft of the LE).
wakeSectionsForSide :: WingModel -> Double -> Double -> [StripResult] -> [WakeSection]
wakeSectionsForSide model side spanM results =
  zipWith section (wmStations model) results
  where
    dr = spanM / fromIntegral (length results)
    section station r =
      let (position, chordAxis, spanAxis, _, _, _) = resultFrame r
          s = resultState r
          speed = max 0.5 (magnitude (stripAirVelocity s))
          chord = spanChord station
          gamma = side * (stripCircCl s + stripCircClSlow s) * speed * chord / 2
          te = addVec position (scaleVec (-0.75 * chord) chordAxis)
      in WakeSection te spanAxis chordAxis dr chord gamma

-- | Advance the wake one step using the just-solved left/right strip results.
-- | Mean per-strip wind delta (local wind minus body-origin wind, body frame)
-- for one wing. This is the extra air motion at that wing that convects its
-- own wake â€” the per-wing wake drift that lets the inside/outside wing in a
-- turn, or a gusted wing, trail its vortices differently.
meanWindDelta :: [StripResult] -> Vec3
meanWindDelta results =
  case results of
    [] -> zeroVec
    _  -> let n = fromIntegral (length results)
          in scaleVec (1/n) (foldl' addVec zeroVec (map (stripWindDelta . resultState) results))

-- Mean spanwise JET velocity VECTOR over a wing: the FREESTREAM (body-origin
-- velocity) projected on the (swept, twisted) span axis, averaged over strips.
-- A swept wing deflects its freestream spanwise; this geometric jetstream
-- convects the wing's own wake spanwise (inboard for back-sweep), so the wake
-- trails a spanwise component instead of purely streamwise. Uses ONLY the
-- freestream (no wake/flap feedback) so it stays mirror-symmetric.
meanSpanDrift :: Vec3 -> [StripResult] -> Vec3
meanSpanDrift originVelocity results =
  case results of
    [] -> zeroVec
    _  -> let n = fromIntegral (length results)
              dotv (Vec3 a b c) (Vec3 d e f) = a*d + b*e + c*f
              spanVec r = let (_,_,spanAxis,_,_,_) = resultFrame r
                          in scaleVec (dotv originVelocity spanAxis) spanAxis
          in scaleVec (1/n) (foldl' addVec zeroVec (map spanVec results))

advanceVehicleWake :: WingModel -> Double -> Vec3 -> Vec3 -> Double -> Wake
                   -> [StripResult] -> [StripResult] -> Wake
advanceVehicleWake model dt originVelocity bodyRates spanM old leftResults rightResults =
  advanceWake dt originVelocity bodyRates spanM
    (meanWindDelta leftResults) (meanWindDelta rightResults)
    (meanSpanDrift originVelocity leftResults) (meanSpanDrift originVelocity rightResults)
    (wakeSectionsForSide model (-1) spanM leftResults)
    (wakeSectionsForSide model 1 spanM rightResults)
    old

-- | Advance the live wake unless the fidelity tier is "off" (no shedding, no
-- loops â€” the induced field is closed-form). Coarse/full both shed loops so the
-- F5 visualization stays alive; only full injects the field back (see
-- 'injectWakeForModel').
advanceVehicleWakeForModel :: Int -> WingModel -> Double -> Vec3 -> Vec3 -> Double -> Wake
                           -> [StripResult] -> [StripResult] -> Wake
advanceVehicleWakeForModel model m dt ov br spanM old l r
  | model == 0 = old { wakeVortices = [], wakePrevious = [], wakeClock = 0 }
  | otherwise  = advanceVehicleWake m dt ov br spanM old l r


-- | Centre of pressure of the fuselage aft-body + tail boom, BEHIND the CG.
-- Everything aft acts like a wing fence / vertical stabiliser; this lever arm
-- turns both the lift and the pressure drag above into a weathervaning yaw
-- moment and a nose-down (restoring) pitch moment.
fuselageAftArm :: Vec3
fuselageAftArm = Vec3 (-0.28) 0 0

-- | Aft-body side/top projected area [mÂ²] used as the lifting-body reference
-- (â‰ˆ0.21 m behind the CG Ã— 0.03 m body height/width; the cross-section is
-- ~square so side and top are equal).
fuselageAftArea :: Double
fuselageAftArea = 0.0063