{-# LANGUAGE BangPatterns #-}
{-# LANGUAGE DerivingStrategies #-}
{-# LANGUAGE StrictData #-}

module Born2Flap.Math.Vehicle
  ( VehicleInput(..)
  , VehicleOutput(..)
  , VehicleState
  , vehicleOscillator
  , defaultVehicle
  , stepVehicle
  , StripState(..)
  , StripResult(..)
  , stripCount
  , wristFoldFraction
  , foldBlend
  , wingRootHeight
  , airDensity
  , surfaceSkinCd
  , surfacePressure
  , surfacePressureCp
  , surfacePressureWith
  , stallOnset
  , finiteWingLiftSlope
  , rollLiftSlope
  , rollLiftSlopeRatio
  , inducedDragCoefficient
  , emptyStrip
  , initialStrips
  , initialStripsN
  , stepWingWithStroke
  , wingLoadsWithStroke
  , prepareWingLoads
  , WingSystem(..), prepareWingSystem
  , stepCoupledWing
  , addVec
  , crossVec
  , scaleVec
  , magnitude
  , zeroVec
  , vx, vy, vz
  , radians
  ) where

import Data.List (zipWith4)

import Born2Flap.Math.RollDynamics (solveImplicitSystem)
import Born2Flap.Math.LiftField
import Born2Flap.Math.Types
import Born2Flap.Math.Simulation
import Born2Flap.Math.Wing (crossflowBaseline, relaxSeparation)
import Born2Flap.Math.Model (WingModel(..), kestrelModel)
import Born2Flap.Math.Planform
  ( WingShape(..), SpanStation(..), shapeStationsAt
  , shapeAspectRatio, shapeSection, stripCount, airDensity )
import Born2Flap.Math.Section
  ( SectionProfile(..), zeroLiftAngle, sectionPitchMomentCoeff
  , membraneCamberTarget, relaxCamber )
import Born2Flap.Math.Structure
  ( SparInventory, WingElasticTable(..), relaxDeflection )
import Born2Flap.Math.Waveform
  ( OscillatorState(..), defaultOscillator, advanceOscillator
  , limiarFromFerocities, shapeWaveWithDerivative )

-- | Finite-wing circulation efficiency. Calibrated against the independent
-- vortex-lattice reference (VLM, V:\aero-eval-rig): the naked 2π·AR/(AR+2)
-- already matches VLM for the high-AR Kestrel wings/fins at ≈0.94, so the old
-- provisional 0.85 read ~10% low. No separate propulsion gain: stroke motion
-- enters through relative velocity.
circulationLiftEfficiency :: Double
circulationLiftEfficiency = 0.94

-- Shared membrane/plate coefficients for wings and ruddervators. Effective
-- low-Re calibration, not measured material data. Pressure is always passive.
-- The realistic band for a two-sided membrane at bird Reynolds numbers
-- (Re 5e4-1.5e5) is Cf ~ 0.007-0.009. This calibration deliberately sits
-- ABOVE that band: with induced drag cut (below), skin friction carries
-- more of the cruise/dive drag, keeping the speed envelope firm. In a dive
-- the anhedral (drooped) wing carries its drag BELOW the CG, so this
-- coefficient doubles as the nose-down tuck lever at the bottom of the
-- craft — the loop-entry lock.
surfaceSkinCd :: Double
surfaceSkinCd = 0.012

-- Separated-flow streamwise drag increment. A stalled wing sheds its leading-
-- edge suction and builds pressure resistance that acts AGAINST the in-plane
-- flow (the drag-rudder authority lever for swept/horizontal flapping), not
-- only spanwise (sideCd below). A stalled airfoil's Cd rises to roughly this
-- value on top of skin + induced, which is what lets the wing-drag yaw
-- out-authority the passive tail fin.
separatedDragCd :: Double
separatedDragCd = 0.6

-- Flat-plate normal-pressure coefficient for wings and ruddervators.
-- Measured flat plates at Re > 1e4 (bird scale) read 1.2-1.3 at 90 deg;
-- 1.3 sits on the measured curve and trims the broadside V^2 drag that
-- hangs at the anhedral lever below the CG (dive tuck) plus the tail
-- fan's crossflow yaw reaction.
surfacePressureCp :: Double
surfacePressureCp = 1.3

-- Spanwise membrane-tension coupling: a real membrane under spanwise tension
-- cannot hold an arbitrary spanwise camber gradient — the tension spreads local
-- pressure-driven billow into a smooth spanwise field. This is the relaxation
-- time of that spreading (per-step coupling fraction = 1 - exp(-dt/tau)). The
-- operator is a Laplacian (relax toward the neighbours' mean), so it is purely
-- redistributive: it conserves the mean camber and can only smooth billow, never
-- create or destroy it. The per-strip membraneCamberTarget stays the local
-- forcing; this term is the spanwise continuity a real membrane adds on top.
membraneSpanCoupleTau :: Double
membraneSpanCoupleTau = 0.03

-- Kinematic viscosity of air at 15 Â°C [mÂ²/s] and the Stokes creeping-flow
-- plate constant (â‰ˆ4Ï€ for a thin strip normal to the flow). Together they
-- form the PHYSICAL low-Reynolds-number normal-force law: a viscous linear
-- term 2Â·CstokesÂ·Î½/cÂ·v that dominates the quadratic pressure only below
-- ~0.005 m/s at our chord scale â€” six orders below the old arbitrary 1.5 m/s
-- floor. Slow differential motion is resisted by real added mass (elastic
-- solve) and spanwise sweep coupling, never by a faked minimum speed.
airKinematicViscosity, surfaceStokesPlateCd :: Double
airKinematicViscosity = 1.48e-5
surfaceStokesPlateCd = 4 * pi

-- Shared wing/tail normal pressure: quadratic vÂ·|v| plus the low-Re viscous
-- linear term. No artificial minimum-speed floor: a surface at rest in still
-- air produces no force, and vanishingly slow motion meets only true viscous
-- drag. @sqrt area@ is the reference chord scale (exact per strip, panel-scale
-- for the fixed fan). The same provisional broadside coefficient applies in
-- glide and flap; it already represents separated pressure resistance.
surfacePressureWith :: Double -> Double -> Double -> Double
surfacePressureWith pressureCp area normalSpeed =
  -0.5 * airDensity * area * normalSpeed
    * (pressureCp * abs normalSpeed
       + 2 * surfaceStokesPlateCd * airKinematicViscosity / max 1e-9 (sqrt area))

surfacePressure :: Double -> Double -> Double
surfacePressure = surfacePressureWith surfacePressureCp

-- | Instantaneous stall onset (0 = attached, 1 = fully separated) for one wing
-- section: the smooth blend of |alphaEff| across the Reynolds-dependent stall
-- angle, with a dynamic delay on alpha rate. This is the single source of
-- truth for the separation relaxation. @prevAlpha@/@camber@ are the strip's previous
-- alpha and camber state.
stallOnset :: Double -> Double -> Double -> Double -> Double -> Double -> Double -> Double
stallOnset dt chordVelocity normalVelocity planarSpeed prevAlpha camber chord =
  let alpha = atan2 (-normalVelocity) chordVelocity
      alphaEff = alpha - zeroLiftAngle camber
      alphaRate = atan2 (sin (alpha - prevAlpha)) (cos (alpha - prevAlpha)) / dt
      reynolds = planarSpeed * chord / airKinematicViscosity
      stallAngle = radians (clamp 10 18 (16 - 1.4 * logBase 10 (max 1 (150000 / reynolds))))
      dynamicDelay = clamp (-0.16) 0.16 (0.018 * alphaRate * signum alphaEff)
  in smoothStep (stallAngle - radians 3) (stallAngle + radians 4) (abs alphaEff - dynamicDelay)

finiteWingLiftSlope :: Double -> Double
finiteWingLiftSlope aspect = 2*pi*aspect/(aspect+2)*circulationLiftEfficiency

-- Anti-symmetric (roll/dihedral) lift slope. The finite-wing reduction above
-- is the SYMMETRIC downwash of the whole bound-vortex sheet (both wings shed
-- same-sign trailing vortices). In the roll/dihedral channel the two wings
-- carry OPPOSITE circulation, so their mutual downwash cancels and the section
-- responds at the 2D section slope, not the reduced 3D slope. This is the
-- downwash-free end of the anti-symmetric lifting-line mode.
rollLiftSlope :: Double
rollLiftSlope = 2 * pi * circulationLiftEfficiency

-- | Factor by which the strip solver's (3D-slope) roll/dihedral lift must be
-- rescaled to use the anti-symmetric slope. Equal to (AR+2)/AR.
rollLiftSlopeRatio :: Double -> Double
rollLiftSlopeRatio aspect = rollLiftSlope / finiteWingLiftSlope aspect

-- Span-efficiency setting. A swept membrane wing at bird Reynolds numbers
-- sits at e ~ 0.8-0.9 in steady glide; a flapping wing's shed wake momentum
-- can transiently beat the ideal elliptical loading, so e > 1 is a live
-- calibration lever, not a physical impossibility. e=1.84 HALVES the
-- drag-due-to-lift: the cost of lift was so high that the circulation drag
-- ate the flap-position pitch moments (anhedral downstroke -> pitch-up,
-- raised wings -> pitch-down) and left the loop unrecoverable. The lift
-- channel keeps its authority; skin friction (above) carries the drag.
inducedDragCoefficient :: Double -> Double -> Double
inducedDragCoefficient aspect cl = cl*cl/(pi*1.84*max 0.01 aspect)

-- Smoothing of the legacy display diagnostic only; not a physical time constant.
springLoadTau :: Double
springLoadTau = 0.05

-- | Articulated wrist fold (model 7 + gearbox-articulation): the hand wing
-- (outboard of the wrist) droops about the body X (forward) axis under spring
-- and aerodynamic load. The fold is an ADDITIONAL dihedral-like rotation of the
-- hand wing, ramped in over the outboard span. Unlike planform dihedral (which
-- rotates the whole wing about the shoulder), the fold PIVOTS the hand wing
-- about the wrist hinge: `stepStripPreparedMotion` keeps the arm wing fixed and
-- rotates only the outboard lever (radius - wristRadius) about the wrist.
-- `foldRad > 0` = droop (hand wing tips down / anhedral).
wristFoldFraction :: Double
wristFoldFraction = 0.40

-- Spanwise blend width over which the wrist hinge ramps in (a compliant
-- membrane transition, not a rigid crease — keeps the F5 arrows and the aero
-- smooth across the hinge).
wristFoldBlendWidth :: Double
wristFoldBlendWidth = 0.08

foldBlend :: Double -> Double
foldBlend fraction = smoothStep wristFoldFraction (wristFoldFraction + wristFoldBlendWidth) fraction

-- | Rotational (Kramer) lift coefficient: the extra circulation a section gains
-- when it pitches about its span axis. This is a provisional coefficient in
-- Cl (q=0.5*rho*V^2) convention, on top of quarter-chord apparent-flow lift.
-- Published Crot coefficients use their own force normalization and reference
-- translation point; a leading-edge value is not directly interchangeable.
-- The contribution follows signed pitch rate, not stroke phase, and can
-- decrease downstroke lift during washout. It is not a pitch-up control gain.
rotationalLiftCoefficient :: Double
rotationalLiftCoefficient = 1.6

-- | Leading-edge-vortex (LEV) amplification. A flapping wing's LEV is not a
-- lift-killer but the OPPOSITE: it pins to the leading edge and SUSTAINS
-- circulation well beyond static stall, which is why flapping wings lift
-- 2-4x a thin airfoil at the high alpha of the power stroke (Ellington
-- hawkmoth; Maxworthy). Two effects, both gated by the continuous lev state
-- (0..1):
--   * levGainMax -- multiplies the attached circulatory lift (the vortex IS
--     extra bound circulation), so at full lev strength the circulation
--     reaches (1 + levGainMax) x the attached value.
--   * levSeparationSuppression -- the LEV keeps the flow attached beyond
--     static stall, so it suppresses the separation that would otherwise
--     kill that circulation. Together they carry the power stroke from a
--     stalled plateau (Cl -> 0) up to Cl ~ 3-4.
levGainMax :: Double
levGainMax = 2.5

levSeparationSuppression :: Double
levSeparationSuppression = 0.7

-- | Steady swept-wing LEV: the spanwise component of the relative wind -- from
-- geometric sweep OR the effective sweep a yawed/skidding turn induces -- rolls
-- into a conical leading-edge vortex that augments bound circulation. Distinct
-- from the dynamic (pitch-rate) LEV above: this one is driven by spanwise flow.
-- It augments the Wagner TARGET circulation (attachedCl), so the lagged
-- stripCircCl states -- and therefore the free wake, which sheds gamma ∝
-- Cl·V·c/2 from those very states -- inherit the SAME circulation. The jetstream
-- and the wake are one circulation, never two independent gains.
spanLevGainMax :: Double
spanLevGainMax = 0.35

-- | Leading-edge suction recovery: a swept wing's leading edge pulls the flow
-- forward (thrust → proverse yaw) and spanwise (jetstream), recovering this
-- fraction of the induced drag. ≤ 1 so it can only REDIRECT the already-charged
-- induced drag -- it cannot create energy. Gated by (1 − separation) because a
-- separated wing has no suction peak to recover.
leSuctionRecovery :: Double
leSuctionRecovery = 0.3

-- | Strength 0..1 of ground effect at a strip height @h@ above the surface,
-- normalised by the total wingspan @b@. 1 on the deck, ~0.135 by one span, so
-- the effect lives on the scale the wing actually spans. EMPIRICAL span-scaled
-- decay, not a universal law: the image-wing model below uses it to raise the
-- effective aspect ratio, so lift-slope gain and induced-drag relief stay
-- consistent through the SAME downwash cancellation. The 2.0 decay keeps the
-- effect felt out to ~0.75-1 span (Prandtl image model dies by one span).
groundEffectFactor :: Double -> Double -> Double
groundEffectFactor h b
  | b <= 0.01 = 0
  | h <= 0    = 1
  | otherwise = exp (-2.0 * h / b)

-- Image-wing aspect-ratio gain: the reflected wing extends the effective
-- aspect ratio. Lift slope rises toward the 2D value AND the induced-drag
-- factor drops through that same effective AR — no free lift multiplier.
-- Strength 0.75 (was 0.5): the classic Prandtl image model gives an effective
-- aspect ratio approaching 2x on the deck, so 0.75 gives a realistic ~43%
-- induced-drag relief at h=0 and ~31% at quarter-span, without the divergence
-- of the raw image model; thick separated wakes weaken the image.
groundEffectAspectGain :: Double
groundEffectAspectGain = 0.75

data VehicleInput = VehicleInput
  { stepSeconds :: !Double
  , bodyVelocityMS :: !Vec3
  , bodyRatesRadS :: !Vec3
  , throttleCommand :: !Double
  , rollCommand :: !Double
  , pitchCommand :: !Double
  , yawCommand :: !Double
  , groundClearanceM :: !Double  -- ^ body-origin height above the surface below [m] (ground effect)
  , bodyUpB :: !Vec3             -- ^ world-up unit vector expressed in the BODY frame (ABI v13)
  } deriving stock (Eq, Show)

data VehicleOutput = VehicleOutput
  { totalForceN :: !Vec3
  , totalMomentNm :: !Vec3
  , totalMechanicalPowerW :: !Double
  , maxSeparation :: !Double
  , firstStalledElement :: !Int
  , outputFlags :: !Int
  } deriving stock (Eq, Show)

data StripState = StripState
  { stripSeparation :: !Double
  , stripPreviousAlpha :: !Double
  , stripPreviousNormalVelocity :: !Double
  , stripLevStrength :: !Double
  , stripCircCl :: !Double   -- ^ FAST lagged circulation (Wagner fast pole, weight 0.335)
  , stripCircClSlow :: !Double -- ^ SLOW lagged circulation (Wagner slow pole, weight 0.165)
  , stripCamber :: !Double   -- ^ current camber @f/c@ (rest camber + membrane billow)
  , stripBendM :: !Double    -- ^ out-of-plane flap deflection [m] (tip up +)
  , stripBendSlope :: !Double  -- ^ flap deflection slope [rad]
  , stripTwistAero :: !Double  -- ^ aeroelastic twist [rad] (nose-up +)
  , stripSpringLoad :: !Double  -- ^ normalized deflection diagnostic 0..1; not energy and never a force multiplier
  , stripBendRateMS :: !Double
  , stripTwistRateRadS :: !Double
  , stripBendSlopeRate :: !Double -- ^ d(deflection slope)/dt, for AC point velocity
  , stripPressureField :: !PressureField
  , stripPosition :: !Vec3    -- ^ deformed force application point in body coordinates
  , stripNormal :: !Vec3      -- ^ deformed surface normal
  , stripLift :: !Vec3        -- ^ circulation force, perpendicular to local flow
  , stripPressure :: !Vec3    -- ^ instantaneous pressure plus relaxing air patch
  , stripDrag :: !Vec3       -- ^ skin, induced and spanwise drag
  , stripMoment :: !Vec3     -- ^ aerodynamic r cross F plus section couple
  , stripAirVelocity :: !Vec3 -- ^ complete velocity through the sampled local wind
  , stripWindDelta :: !Vec3   -- ^ local wind minus body-origin wind, body frame
  , stripWakeVelocity :: !Vec3 -- ^ wake-induced air velocity at this strip (body-aligned air frame)
  } deriving stock (Eq, Show)
emptyStrip :: StripState
emptyStrip = StripState 0 0 0 0 0 0 0 0 0 0 0 0 0 0 emptyPressureField zeroVec (Vec3 0 0 1) zeroVec zeroVec zeroVec zeroVec zeroVec zeroVec zeroVec

data VehicleState = VehicleState
  { vehicleOscillator :: !OscillatorState
  , leftStrips :: ![StripState]
  , rightStrips :: ![StripState]
  } deriving stock (Eq, Show)

data StripResult = StripResult
  { resultState :: ~StripState
  , resultForce :: !Vec3
  , resultMoment :: !Vec3
  , resultLift :: !Vec3              -- ^ circulation lift force (Kutta-Joukowski), pre-drag/pre-pressure
  , resultPower :: !Double
  , resultSectionMoment :: !Double  -- ^ twist-driving moment about the LE elastic axis [NÂ·m] (nose-up +)
  , resultBendMoment :: !Double     -- ^ moment conjugate to the local bend angle
  , resultFrame :: !(Vec3,Vec3,Vec3,Vec3,Vec3,Vec3) -- position, chord, span, normal, flow, flap velocity
  } deriving stock (Eq, Show)

-- | Strips initialised to the rest camber of the default wing (so the membrane
-- model starts from the built-in camber line, not a flat plate).
initialStripsN :: Int -> [StripState]
initialStripsN n =
  [ emptyStrip {stripCamber = spRestCamber (shapeSection (wmWing kestrelModel) fraction)}
  | i <- [0 .. n - 1]
  , let fraction = (fromIntegral i + 0.5) / fromIntegral n
  ]

initialStrips :: [StripState]
initialStrips = initialStripsN stripCount

defaultVehicle :: VehicleState
defaultVehicle = VehicleState defaultOscillator initialStrips initialStrips

stepVehicle :: VehicleInput -> VehicleState -> (VehicleOutput, VehicleState)
stepVehicle input state =
  case runSimulation transaction state of
    Left flag | flag==2 && stepSeconds input>1/7680 && stepSeconds input<=0.05
                && all finite (vecValues(bodyVelocityMS input)++vecValues(bodyRatesRadS input)
                     ++[throttleCommand input,rollCommand input,pitchCommand input,yawCommand input]) ->
      let half=input {stepSeconds=stepSeconds input/2}
          (a,middle)=stepVehicle half state
          (b,final)=stepVehicle half middle
          average u v=scaleVec 0.5 (addVec u v)
      in if outputFlags a/=0 || outputFlags b/=0 then (zeroOutput flag,state)
         else (b {totalForceN=average(totalForceN a)(totalForceN b)
                 ,totalMomentNm=average(totalMomentNm a)(totalMomentNm b)
                 ,totalMechanicalPowerW=0.5*(totalMechanicalPowerW a+totalMechanicalPowerW b)
                 ,maxSeparation=max(maxSeparation a)(maxSeparation b)},final)
              | otherwise -> (zeroOutput flag, state)
    Right result -> result
  where
    transaction = do
      old <- getState
      let (output, next) = stepVehicleUnchecked input old
      if outputFlags output /= 0
        then abort (outputFlags output)
        else putState next >> pure output

stepVehicleUnchecked :: VehicleInput -> VehicleState -> (VehicleOutput, VehicleState)
stepVehicleUnchecked input state
  | not (finite dt) || dt <= 0 || dt > 0.05 = (zeroOutput 1, state)
  | not (all finite (vecValues (bodyVelocityMS input) ++ vecValues (bodyRatesRadS input)
      ++ [throttleCommand input, rollCommand input, pitchCommand input, yawCommand input])) =
      (zeroOutput 2, state)
  | otherwise =
      let throttle = clamp 0 1 (throttleCommand input)
          rates = bodyRatesRadS input
          -- Rate damping is deliberately inside the deterministic math core.
          rollMix = clamp (-1) 1 (rollCommand input - 0.22 * vx rates)
          pitchMix = clamp (-1) 1 (pitchCommand input - 0.18 * vy rates)
          yawMix = clamp (-1) 1 (yawCommand input - 0.16 * vz rates)
          -- Waveform drive: throttle sets the beat (cadence) and base ferocity;
          -- pitch biases stroke vs return ferocity (thrust timing), matching the
          -- firmware's balanceâ†’ferocity-asymmetry coupling.
          cadenceTarget = 2 * pi * (1.2 + 3.8 * throttle)
          baseFerocity = 1 + 7 * throttle
          strokeFerocity = clamp 0 8 (baseFerocity + 0.6 * pitchMix)
          returnFerocity = clamp 0 8 (baseFerocity - 0.6 * pitchMix)
          limiarShared = limiarFromFerocities strokeFerocity returnFerocity
          (phase, nextOscillator) = advanceOscillator cadenceTarget 1 0 dt (vehicleOscillator state)
          (pulse, pulseDeriv) = shapeWaveWithDerivative phase strokeFerocity returnFerocity limiarShared 0 0 0
          pulseRate = pulseDeriv * oscCadence nextOscillator
          (leftResults, leftNext) = stepWing (-1) pulse pulseRate throttle rollMix input (leftStrips state)
          (rightResults, rightNext) = stepWing 1 pulse pulseRate throttle rollMix input (rightStrips state)
          wingResults = leftResults ++ rightResults
          wingForce = foldr (addVec . resultForce) zeroVec wingResults
          wingMoment = foldr (addVec . resultMoment) zeroVec wingResults
          speed = magnitude (bodyVelocityMS input)
          bodyDrag = scaleVec (-0.5 * airDensity * 0.0004 * speed) (bodyVelocityMS input)
          tailArm = Vec3 (-0.48) 0 0
          tailVelocity = addVec (bodyVelocityMS input) (crossVec rates tailArm)
          tailQArea = 0.5 * airDensity * 0.0015 * magnitude tailVelocity * magnitude tailVelocity
          -- Fixed tailplane incidence: a small, always-on DOWN force (negative z
          -- lift) proportional to dynamic pressure, providing pitch trim; the
          -- stick adds control lift on top of it.
          tailTrimDownforce = -0.08 * tailQArea
          tailForce = addVec (scaleVec tailQArea (Vec3 0 (-yawMix) (-pitchMix)))
                             (Vec3 0 0 tailTrimDownforce)
          tailMoment = crossVec tailArm tailForce
          force = addVec wingForce (addVec bodyDrag tailForce)
          moment = addVec wingMoment tailMoment
          separations = map (stripSeparation . resultState) wingResults
          maximumSeparation = maximum (0 : separations)
          stalled = firstIndex (> 0.60) separations
          power = sum (map resultPower wingResults)
          flags = if all finite (vecValues force ++ vecValues moment ++ [power]) then 0 else 2
          output = if flags == 0
                     then VehicleOutput force moment power maximumSeparation stalled flags
                     else zeroOutput flags
      in (output, VehicleState nextOscillator leftNext rightNext)
  where
    dt = stepSeconds input

stepWing :: Double -> Double -> Double -> Double -> Double -> VehicleInput -> [StripState]
         -> ([StripResult], [StripState])
stepWing side pulse pulseRate throttle rollMix input states =
   let amplitude = radians (12 + 38 * throttle) * clamp 0.55 1.35 (1 - side * 0.22 * rollMix)
       stroke = amplitude * pulse
       strokeRate = amplitude * pulseRate
   in stepWingWithStroke True side stroke strokeRate input kestrelModel 0 states

-- | Step one wing given the *actual* flap angle [rad] and flap rate [rad/s],
-- independent of how they were produced (firmware mixer + servo, or the
-- legacy throttle drive). This is the primitive the firmware-emulation loop
-- uses to close the aeroâ†’servo-load feedback. Lift comes only from the wing's
-- motion through the air and the bound/LEV circulation it sustains; weight is
-- carried by the vehicle mass budget, never handed to the strips.
stepWingWithStroke :: Bool -> Double -> Double -> Double -> VehicleInput -> WingModel -> Double -> [StripState]
                   -> ([StripResult], [StripState])
stepWingWithStroke flapping side stroke strokeRate input model incidenceRad states =
   stepCoupledWing flapping side stroke strokeRate strokeRate strokeRate input model incidenceRad states

-- Force-only evaluation for the implicit roll Jacobian. Structural integration
-- and separation transport only modify next state; commit those once after
-- solving, rather than doing a full beam solve at every trial velocity.
wingLoadsWithStroke :: Bool -> Double -> Double -> Double -> Double -> VehicleInput -> WingModel -> Double -> [StripState] -> [StripResult]
wingLoadsWithStroke flapping side stroke rate phaseRate input model incidenceRad states =
  let aspect = shapeAspectRatio (wmWing model)
      stations = wmStations model
  in zipWith (\i s -> stepStripPrepared (stations !! i) aspect True phaseRate flapping side stroke input incidenceRad (wmWing model) 0 0 i s (vx (bodyRatesRadS input)) rate rate)
       [0..] states

-- Geometry and material history are shared by all trial velocities. The host
-- solves these four elastic coordinates together with body roll and hinges.
data WingSystem = WingSystem
  { wingInitialRates :: (Double,Double)
  , wingTrialLoads :: Double -> Double -> Double -> (Double,Double) -> [StripResult]
  , wingTrialMotion :: Vec3 -> Vec3 -> Double -> Double -> (Double,Double) -> [StripResult]
  , wingElasticResidual :: (Double,Double) -> [StripResult] -> (Double,Double)
  , wingCommit :: [StripResult] -> ([StripResult],[StripState])
  }

prepareWingSystem :: Bool -> Double -> Double -> Double -> VehicleInput -> WingModel -> Double -> Double -> Double -> Int -> [StripState] -> WingSystem
prepareWingSystem flapping side stroke phaseRate input model incidenceRad camberBias foldRad aeroDetail states =
  let wp = wmWing model
      stations = wmStations model
      n = length stations
      aspect = shapeAspectRatio wp
      -- Replicate withWingCamberBias' blend here, on the cached station table,
      -- so the per-step model rebuild (and its table recomputation) disappears
      -- from the hot path entirely.
      bias = max (-0.01) (min 0.01 camberBias)
      (initial,deform,residual,finish) = prepareStructure side stroke input (wmElastic model) wp stations states
      -- Hoist the wing-level + strip-level static geometry out of the residual
      -- loop: it is recomputed once per step, then shared across every trial
      -- velocity of the implicit solve (previously each of the ~60 residual
      -- evaluations re-derived the full mount/hinge/sweep/bend-offset frame).
      wingGeom = prepareWingGeom n side stroke wp
      stripGeoms = map (prepareStripGeom wingGeom side stroke incidenceRad bias foldRad) stations
      rawMotion rates deltaVelocity rate commonRate elastic = zipWith
        (\g s -> stepStripMotion wingGeom g aspect True aeroDetail side input s rates deltaVelocity rate commonRate)
        stripGeoms (deform elastic)
      raw rollRate rate commonRate = rawMotion (Vec3 rollRate (vy(bodyRatesRadS input)) (vz(bodyRatesRadS input))) zeroVec rate commonRate
      commit rs = let results=transportCamber side input
                              (transportSeparation side input (wsSpanM wp) (map spanSweep stations) (map finish rs))
                  in (results,map resultState results)
  in WingSystem initial raw rawMotion residual commit

prepareWingLoads :: Bool -> Double -> Double -> Double -> VehicleInput -> WingModel -> Double -> [StripState]
                 -> Double -> Double -> Double -> [StripResult]
prepareWingLoads flapping side stroke phaseRate input model incidenceRad states =
  let system=prepareWingSystem flapping side stroke phaseRate input model incidenceRad 0 0 2 states
      (vb,vt)=wingInitialRates system
  in \rollRate rate common ->
    let loads b t=wingTrialLoads system rollRate rate common (b,t)
        residual [b,t]=let (rb,rt)=wingElasticResidual system (b,t) (loads b t) in [rb,rt]
        residual _=error "elastic coordinate count"
        solved=solveImplicitSystem residual [vb,vt]
    in case solved of Just [b,t] -> loads b t; _ -> loads (0/0) (0/0)

-- Commit aero memory/structure after the implicit solve using the same loads
-- as its residual. Hysteretic state transitions are not Newton unknowns.
stepCoupledWing :: Bool -> Double -> Double -> Double -> Double -> Double -> VehicleInput -> WingModel -> Double -> [StripState]
                -> ([StripResult], [StripState])
stepCoupledWing flapping side stroke rate phaseRate commonRate input model incidenceRad states =
  let wp=wmWing model
      raw=prepareWingLoads flapping side stroke phaseRate input model incidenceRad states (vx (bodyRatesRadS input)) rate commonRate
      results=transportSeparation side input (wsSpanM wp) (map spanSweep (wmStations model)) raw
  in (results,map resultState results)

-- Reference Kestrel height for legacy diagnostic callers. Production geometry
-- reads the selected wing's mount height, shared with mass and hinge dynamics.
wingRootHeight :: Double
wingRootHeight = wsRootHeightM (wmWing kestrelModel)

stepStrip :: Bool -> Double -> Bool -> Double -> Double -> VehicleInput -> Double -> WingShape -> Int -> StripState -> Double -> Double -> Double -> StripResult
stepStrip implicitLoads phaseRate flapping side stroke input incidenceRad wp index old rollRate rate common =
  stepStripPrepared (shapeStationsAt wp stripCount !! index) (shapeAspectRatio wp)
    implicitLoads phaseRate flapping side stroke input incidenceRad wp 0 0 index old rollRate rate common

-- Planform interpolation is invariant during the nonlinear solve. Share it
-- across all trial elastic velocities instead of sorting/resampling the
-- outline again for each Jacobian column.
stepStripPrepared :: SpanStation -> Double -> Bool -> Double -> Bool -> Double -> Double -> VehicleInput -> Double -> WingShape -> Double -> Double -> Int -> StripState -> Double -> Double -> Double -> StripResult
stepStripPrepared station aspectRatio implicitLoads phaseRate flapping side stroke input incidenceRad wp camberBias foldRad index old rollRate rate common =
  stepStripPreparedMotion station aspectRatio implicitLoads phaseRate flapping side stroke input incidenceRad wp camberBias foldRad index old
    (Vec3 rollRate (vy(bodyRatesRadS input)) (vz(bodyRatesRadS input))) zeroVec rate common

-- Wing-level static geometry: identical for every strip, computed once per
-- step instead of once per strip per residual evaluation. Everything here is
-- independent of the elastic coordinates and the trial velocities, so hoisting
-- it out of the Newton residual loop is EXACT (no physics change).
data WingGeom = WingGeom
  { wgSpanM         :: !Double
  , wgDr            :: !Double
  , wgShoulderM     :: !Double
  , wgMountX        :: !Double
  , wgRootHeight    :: !Double
  , wgWristRadius   :: !Double
  , wgHingeAxis     :: !Vec3
  , wgCosU          :: !Double
  , wgSinU          :: !Double
  , wgSweep0        :: !Double
  , wgCosSweep0     :: !Double
  , wgSinSweep0     :: !Double
  , wgMountPitchRad :: !Double
  , wgCosMountServo :: !Double
  }

-- Strip-level static geometry: depends on the span station but NOT on the
-- elastic coordinates or trial velocities. Recomputed once per step per strip
-- and shared across all residual evaluations of the implicit solve.
data StripGeom = StripGeom
  { sgChord          :: !Double
  , sgTwist          :: !Double
  , sgRadius         :: !Double
  , sgFraction       :: !Double
  , sgSweepTotal     :: !Double
  , sgCosSweep       :: !Double
  , sgSinSweep       :: !Double
  , sgFoldHere       :: !Double
  , sgSpanDihed      :: !Double
  , sgDihedralApprox :: !Double
  , sgChordBase      :: !Vec3
  , sgSpanArm        :: !Vec3
  , sgLeadingEdgeBase:: !Vec3
  , sgBendDir        :: !Vec3
  , sgStaticAngle    :: !Double
  , sgProfile        :: !SectionProfile
  }

prepareWingGeom :: Int -> Double -> Double -> WingShape -> WingGeom
prepareWingGeom n side stroke wp =
  let mountRad = radians (wsMountAngleDeg wp)
      servoPitchRad = radians (wsServoPitchDeg wp)
      armRad = radians (wsArmAngleDeg wp)
      wingPitchRad = radians (wsWingPitchDeg wp)
      sweep0 = mountRad + armRad
      hingeAxis = Vec3 (cos mountRad * cos servoPitchRad) (side * sin mountRad * cos servoPitchRad) (sin servoPitchRad)
      u = side * stroke
  in WingGeom (wsSpanM wp) (wsSpanM wp / fromIntegral n) (wsShoulderM wp)
       (wsMountX wp) (wsRootHeightM wp) (wsShoulderM wp + wsSpanM wp * wristFoldFraction)
       hingeAxis (cos u) (sin u) sweep0 (cos sweep0) (sin sweep0)
       (servoPitchRad + wingPitchRad) (cos mountRad * cos servoPitchRad)

prepareStripGeom :: WingGeom -> Double -> Double -> Double -> Double -> Double -> SpanStation -> StripGeom
prepareStripGeom wg side stroke incidenceRad camberBias foldRad station =
  let fraction = spanFraction station
      radius = wgShoulderM wg + wgSpanM wg * fraction
      chord = spanChord station
      twist = spanTwist station
      sweepTotal = wgSweep0 wg + spanSweep station
      foldHere = foldRad * foldBlend fraction
      dihed = spanDihed station
      dihedralApprox = stroke * wgCosMountServo wg + dihed - foldHere
      sectionBase = spanSection station
      camberBlend = let t = clamp 0 1 (fraction / 0.16) in t * t * (3 - 2 * t)
      profile = if abs camberBias < 1e-12
                  then sectionBase
                  else sectionBase { spRestCamber = spRestCamber sectionBase + camberBlend * camberBias }
      chordS = Vec3 (cos sweepTotal) (side * sin sweepTotal) 0
      chordBase = rotateByCosSin (wgCosU wg) (wgSinU wg) (wgHingeAxis wg) chordS
      spanRest0 = rotateX (side * dihed) (Vec3 (negate (wgSinSweep0 wg)) (side * wgCosSweep0 wg) 0)
      outboard = radius - wgWristRadius wg
      spanArm = if outboard > 0
                  then addVec (scaleVec (wgWristRadius wg) spanRest0)
                         (rotateX (negate (side * foldHere)) (scaleVec outboard spanRest0))
                  else scaleVec radius spanRest0
      leadingEdgeBase = addVec (Vec3 (wgMountX wg) 0 (wgRootHeight wg))
                         (rotateByCosSin (wgCosU wg) (wgSinU wg) (wgHingeAxis wg)
                            (addVec (scaleVec (negate (spanLeadX station)) (Vec3 1 0 0)) spanArm))
      bendDir = rotateX (side * dihedralApprox) (Vec3 0 0 1)
  in StripGeom chord twist radius fraction sweepTotal (cos sweepTotal) (sin sweepTotal)
       foldHere dihed dihedralApprox chordBase spanArm leadingEdgeBase bendDir
       (incidenceRad + twist + wgMountPitchRad wg) profile

-- | Strip aerodynamics with the static geometry hoisted out of the residual
-- loop. Only the elastic coordinates (bend/bendSlope/aeroTwist) and the trial
-- velocities are recomputed per residual evaluation; everything else comes from
-- the precomputed @WingGeom@/@StripGeom@. Produces bit-equivalent results to
-- @stepStripPreparedMotion@ (same expressions, same evaluation, only the static
-- trig moved out).
-- | Wake-capture strength on the UPSTROKE. 1.0 = full downwash (no capture,
-- the pre-capture behaviour); 0.0 = the upstroke sees no wake at all;
-- negative = the upstroke re-encounters the just-shed vortices as upwash.
-- Physically the wing re-enters a fraction of its own downstroke wake, so a
-- small negative value (-0.5 = half the downwash recovered as upwash) is the
-- reduced-order analogue of the UVLM upwash Ptera Software computes. The
-- effect is bounded by the wake's own magnitude (~0.05 m/s against ~6 m/s
-- airspeed), so this fine-tunes lift during the near-unloaded upstroke without
-- inventing roll or yaw authority.
wakeCaptureUpstroke :: Double
wakeCaptureUpstroke = -0.5

-- | Per-strip aero evaluation. @aeroDetail@ is the unsteady fidelity tier:
--   0 = steady (Wagner memory, LEV relaxation, stall hysteresis and membrane
--       camber lag all disabled — circulation/separation/camber snap to target);
--   1 = unsteady circulation + LEV relaxation, steady separation + camber;
--   2 = full (all relaxed: Wagner + LEV + stall hysteresis + membrane camber).
stepStripMotion :: WingGeom -> StripGeom -> Double -> Bool -> Int -> Double -> VehicleInput -> StripState -> Vec3 -> Vec3 -> Double -> Double -> StripResult
stepStripMotion wg sg aspectRatio implicitLoads aeroDetail side input old rates deltaVelocity strokeRate _commonRate =
  let dt = stepSeconds input
      bend = stripBendM old
      bendSlope = stripBendSlope old
      aeroTwist = stripTwistAero old
      camberPrev = stripCamber old
      dihedralBase = sgSpanDihed sg + atan bendSlope - sgFoldHere sg
      spanS = rotateX (side * dihedralBase) (Vec3 (negate (sgSinSweep sg)) (side * sgCosSweep sg) 0)
      normalS = rotateX (side * dihedralBase) (Vec3 0 0 1)
      spanBase = rotateByCosSin (wgCosU wg) (wgSinU wg) (wgHingeAxis wg) spanS
      normalBase = rotateByCosSin (wgCosU wg) (wgSinU wg) (wgHingeAxis wg) normalS
      ci = cos (sgStaticAngle sg + aeroTwist)
      si = sin (sgStaticAngle sg + aeroTwist)
      chordAxis = addVec (scaleVec ci (sgChordBase sg)) (scaleVec si normalBase)
      normal = addVec (scaleVec ci normalBase) (scaleVec (negate si) (sgChordBase sg))
      spanAxis = spanBase
      leadingEdge = addVec (sgLeadingEdgeBase sg) (scaleVec bend (sgBendDir sg))
      position = addVec leadingEdge (scaleVec (-0.25*sgChord sg) chordAxis)
      stripHeightM = dotVector position (bodyUpB input)
      ge = groundEffectFactor (groundClearanceM input + stripHeightM) (2*wgSpanM wg)
      flapVelocity = scaleVec (side*strokeRate)
                       (crossVec (wgHingeAxis wg) (addVec position (Vec3 (-wgMountX wg) 0 (-wgRootHeight wg))))
      -- Wake capture (reduced-order analogue of the UVLM upwash Ptera Software
      -- computes at its moving collocation points). On the DOWNSTROKE
      -- (flap z < 0) the wing flies in the downwash of its own trailing
      -- vortices — full induced velocity (capture=1). On the UPSTROKE the
      -- wing sweeps back up THROUGH the vortices it just shed, re-encountering
      -- them as upwash, so the normal component of the induced velocity is
      -- reversed toward upwash (capture=wakeCaptureUpstroke, negative). This
      -- is the only physically-supported way the wake can ADD lift to a wing
      -- (instead of the downwash that always reduces it); a fixed AC sample
      -- alone can never do it because it stays in the downwash region.
      wakeNormalComp = dotVector (stripWakeVelocity old) normal
      capture = if z flapVelocity < 0 then 1 else wakeCaptureUpstroke
      capturedWake = addVec (stripWakeVelocity old)
                       (scaleVec ((capture - 1) * wakeNormalComp) normal)
      velocity = addVec (bodyVelocityMS input)
                  (scaleVec (-1) (addVec (stripWindDelta old) capturedWake))
      bendAngleRate = stripBendSlopeRate old / (1+bendSlope*bendSlope)
      bendAxis = rotateByCosSin (wgCosU wg) (wgSinU wg) (wgHingeAxis wg) (Vec3 side 0 0)
      bendRotationVelocity = scaleVec bendAngleRate
        (crossVec bendAxis (scaleVec (-0.25*sgChord sg) chordAxis))
      elasticVelocity = addVec
        (scaleVec (stripBendRateMS old) (sgBendDir sg))
        (scaleVec (-0.25*sgChord sg*stripTwistRateRadS old) normal)
      sectionVelocity = addVec deltaVelocity (addVec bendRotationVelocity (addVec elasticVelocity (addVec velocity (addVec (crossVec rates position) flapVelocity))))
      flapOmega = scaleVec (side*strokeRate) (wgHingeAxis wg)
      sectionOmega = addVec rates (addVec flapOmega
        (addVec (scaleVec bendAngleRate bendAxis)
                (scaleVec (-side*stripTwistRateRadS old) spanAxis)))
      dot (Vec3 a b c) (Vec3 d e f) = a*d + b*e + c*f
      chordVelocity = dot sectionVelocity chordAxis
      normalVelocity = dot sectionVelocity normal
      spanVelocity = dot sectionVelocity spanAxis
      planarSpeed = sqrt (chordVelocity * chordVelocity + normalVelocity * normalVelocity)
      safeSpeed = max 1.0e-6 planarSpeed
      totalSpeed = sqrt (planarSpeed * planarSpeed + spanVelocity * spanVelocity)
      cosSweep = planarSpeed / max 1.0e-6 totalSpeed
      sinSweep = clamp (-1) 1 (spanVelocity / max 1.0e-6 totalSpeed)
      alpha = atan2 (-normalVelocity) chordVelocity
      alphaEff = alpha - zeroLiftAngle camberPrev
      alphaDelta = alpha - stripPreviousAlpha old
      alphaRate = atan2 (sin alphaDelta) (cos alphaDelta) / dt
      reynolds = planarSpeed * sgChord sg / 1.48e-5
      wagnerOn = aeroDetail >= 1
      relaxOn  = aeroDetail >= 2   -- stall hysteresis + membrane-camber lag
      stallAngle = radians (clamp 10 18 (16 - 1.4 * logBase 10 (max 1 (150000 / reynolds))))
      target = stallOnset dt chordVelocity normalVelocity planarSpeed (stripPreviousAlpha old) camberPrev (sgChord sg)
      sepLag = if relaxOn
        then let separating = target > stripSeparation old
                 tau = if separating then 0.045 else 0.060
                 UnitInterval relaxedSep = relaxSeparation (Seconds dt) (Seconds tau)
                                             (clamp01 (stripSeparation old)) (clamp01 target)
             in relaxedSep
        else clamp 0 1 target
      levStatic = clamp 0 1 ((abs alphaEff - 0.85 * stallAngle) / (0.15 * stallAngle))
      levDynamic = clamp 0 1 (abs (sgChord sg * alphaRate) / (1.5 * max 0.5 safeSpeed))
      -- Wake-driven LEV: the shed vortex sheet's UPWASH (wake flow toward the
      -- suction side, i.e. negative normal component) rolls the leading-edge
      -- shear layer into the vortex directly — distinct from the far-field
      -- alpha path. Downwash (positive normal comp) does NOT feed it, so steady
      -- still-air flight (pure self-downwash) stays on the alpha/rate LEV only;
      -- the upstroke re-encounter and the inside wing of a turn light it up.
      levWake = clamp 0 1 (abs wakeNormalComp / (0.25 * max 0.5 safeSpeed))
      levTarget = clamp 0 1 (max levStatic (max levDynamic levWake))
      levRelax = 1 - exp (-dt / if levTarget > stripLevStrength old then 0.020 else 0.060)
      lev = if wagnerOn
        then clamp 0 1 (stripLevStrength old + levRelax * (levTarget - stripLevStrength old))
        else levTarget
      effectiveAspect = aspectRatio * (1 + groundEffectAspectGain * ge)
      liftSlope = finiteWingLiftSlope effectiveAspect
      -- Signed inboard spanwise flow (-sinSweep): swept-back geometry gives both
      -- wings a negative spanVelocity (inboard flow) so the baseline stays
      -- symmetric, but a yawed/skidding turn adds a differential spanwise flow
      -- whose SIGN flips per wing -- the windward wing gets more inboard flow
      -- (stronger LEV → more lift) and the leeward wing less. That first-order
      -- differential is the sweep-dihedral roll/yaw authority the turn needs;
      -- |sinSweep| would wash it out to a second-order residue.
      attachedCl = clamp (-1.9) 1.9 (liftSlope * alphaEff)
                   * (1 + spanLevGainMax * (- sinSweep) * (1 - effSeparation))
      wagnerFastTau = clamp 0.005 0.12 (sgChord sg / (0.6 * max 0.5 safeSpeed))
      wagnerSlowTau = clamp 0.005 0.25 (sgChord sg / (0.091 * max 0.5 safeSpeed))
      circFast = if wagnerOn then relaxCamber dt wagnerFastTau (stripCircCl old) attachedCl else attachedCl
      circSlow = if wagnerOn then relaxCamber dt wagnerSlowTau (stripCircClSlow old) attachedCl else attachedCl
      circMemory = if not wagnerOn
        then 0.5 * attachedCl
        else if implicitLoads
          then 0.335 * stripCircCl old + 0.165 * stripCircClSlow old
          else 0.335 * circFast + 0.165 * circSlow
      circClForce = 0.5 * attachedCl + circMemory
      sectionPitchRate = -side * dot sectionOmega spanAxis
      rotationalCl = clamp (-0.65) 0.65 (rotationalLiftCoefficient * sgChord sg * sectionPitchRate / safeSpeed)
      forceSeparation = if implicitLoads then stripSeparation old else sepLag
      levStrengthFrozen = if implicitLoads then stripLevStrength old else lev
      effSeparation = forceSeparation * (1 - levSeparationSuppression * levStrengthFrozen)
      levGainFactor = 1 + levGainMax * levStrengthFrozen
      circulatoryCl = (1 - effSeparation) * circClForce * levGainFactor
      cl = circulatoryCl + rotationalCl
      camberTarget = membraneCamberTarget (sgProfile sg)
                       (clamp (-12) 12 (dot force normal / max 1e-9 (q * area)))
      camberNext = if relaxOn
        then relaxCamber dt (spMembraneTau (sgProfile sg)) camberPrev camberTarget
        else camberTarget
      inducedCd = inducedDragCoefficient effectiveAspect cl
      cd = surfaceSkinCd + inducedCd + separatedDragCd * forceSeparation
      sideCd = 0.02 + 0.12 * forceSeparation
      area = sgChord sg * wgDr wg
      q = 0.5 * airDensity * planarSpeed * planarSpeed
      lift = q * area * cl
      drag = q * area * cd
      flowX = chordVelocity / safeSpeed
      flowZ = normalVelocity / safeSpeed
      liftPart = scaleVec (lift / safeSpeed)
                   (crossVec sectionVelocity (scaleVec side spanAxis))
      profileDrag = scaleVec (-drag / safeSpeed)
                      (addVec (scaleVec chordVelocity chordAxis) (scaleVec normalVelocity normal))
      spanDrag = scaleVec (-0.5 * airDensity * area * sideCd * abs spanVelocity * spanVelocity) spanAxis
      leSuctionMag = leSuctionRecovery * (1 - effSeparation) * q * area * inducedCd
      leSuctionForce = scaleVec leSuctionMag
                         (addVec (scaleVec (-cosSweep) chordAxis)
                                 (scaleVec sinSweep spanAxis))
      oldPatch = stripPressureField old
      pressureAt (s,w) =
        let offset=scaleVec ((0.25-s)*sgChord sg) chordAxis
            localVelocity=addVec sectionVelocity (crossVec sectionOmega offset)
            localForce=scaleVec (w*surfacePressure area (dot localVelocity normal)) normal
        in (localForce,crossVec offset localForce)
      pressureGradient=sgChord sg*dot (crossVec sectionOmega chordAxis) normal
      pressureZero=0.25+normalVelocity/pressureGradient
      pressureIntervals=if abs pressureGradient>1e-12 && pressureZero>0 && pressureZero<1
        then [(0,pressureZero),(pressureZero,1)] else [(0,1)]
      pressurePanels=map pressureAt
        [((a+b)/2+sign*(b-a)/(2*sqrt 3),(b-a)/2)
         | (a,b)<-pressureIntervals,sign<-[-1,1]]
      quadraticPressure=foldr (addVec . fst) zeroVec pressurePanels
      pressureCouple=foldr (addVec . snd) zeroVec pressurePanels
      force = addVec quadraticPressure (addVec liftPart (addVec profileDrag (addVec spanDrag leSuctionForce)))
      nextLoad = fieldLoad oldPatch + (1-exp(-dt/0.15))
                   * (magnitude liftPart + magnitude quadraticPressure - fieldLoad oldPatch)
      nextPatch = PressureField zeroVec (transportVector dt rates normal) nextLoad
      cm0 = sectionPitchMomentCoeff camberPrev (spReflex (sgProfile sg))
      sectionPitchMoment = cm0 * q * sgChord sg * sgChord sg * wgDr wg
      leMoment = addVec pressureCouple
        (crossVec (addVec position (scaleVec (-1) leadingEdge)) force)
      sectionTwistMoment = -side * dot leMoment spanAxis + sectionPitchMoment
      sectionCouple = addVec pressureCouple (scaleVec (-side*sectionPitchMoment) spanAxis)
      sectionBendMoment = dot bendAxis (addVec
        (crossVec (addVec position (scaleVec (-1) leadingEdge)) force) sectionCouple)
      moment = addVec (crossVec position force) sectionCouple
      power = negate (dot force flapVelocity + dot sectionCouple flapOmega)
      dragDiag = addVec leSuctionForce
                   (addVec (scaleVec (-drag*flowX) chordAxis)
                     (addVec (scaleVec (-drag*flowZ) normal) spanDrag))
      pressureDiag = addVec force (scaleVec (-1) (addVec liftPart dragDiag))
      next = old { stripSeparation = sepLag, stripPreviousAlpha = alpha
                 , stripPreviousNormalVelocity = normalVelocity, stripLevStrength = lev
                 , stripCircCl = circFast, stripCircClSlow = circSlow
                 , stripCamber = camberNext, stripPressureField = nextPatch
                 , stripPosition = position, stripNormal = normal
                 , stripLift = liftPart, stripPressure = pressureDiag
                 , stripDrag = dragDiag
                 , stripMoment = moment
                 , stripAirVelocity = sectionVelocity }
 in StripResult next force moment liftPart power sectionTwistMoment sectionBendMoment (position,chordAxis,spanAxis,normal,sectionVelocity,flapVelocity)

stepStripPreparedMotion :: SpanStation -> Double -> Bool -> Double -> Bool -> Double -> Double -> VehicleInput -> Double -> WingShape -> Double -> Double -> Int -> StripState -> Vec3 -> Vec3 -> Double -> Double -> StripResult
{-# NOINLINE stepStripPreparedMotion #-}
stepStripPreparedMotion station aspectRatio implicitLoads _phaseRate _flapping side stroke input incidenceRad wp camberBias foldRad _index old =
  let !dt = stepSeconds input
      !fraction = spanFraction station
      !spanM = wsSpanM wp
      !dr = spanM / fromIntegral stripCount
      -- Spanwise lever arm from the shoulder hinge: the wing root sits at the
      -- shoulder distance outboard of the body centreline, then the wing's own
      -- span runs rootâ†’tip.
      !radius = wsShoulderM wp + spanM * fraction
      !chord = spanChord station
      !twist = spanTwist station
      -- Exact 3D hinge kinematics. The flap hinge axis is the body X axis
      -- yawed by mountRad in the horizontal plane and pitched by servoPitchRad,
      -- and the WHOLE wing follows
      -- one rigid rotation about it, with u = side*stroke so a positive stroke
      -- raises BOTH wings. Position, velocity and the section frame come from
      -- the same transform (no mixed-axis decomposition), so a yawed+pitched hinge
      -- (forward-swept ornithopters) gets its true sweep/incidence coupling.
      -- The wing mount yaws the neutral sweep by armRad ON TOP of the servo mount
      -- (sweep0 = mountRad + armRad); planform
      -- dihedral and the aeroelastic bend slope rotate the section about the
      -- neutral chord axis. All four mount angles are zero for the kestrel, so it
      -- keeps pure parallel flapping.
      !mountRad = radians (wsMountAngleDeg wp)
      !servoPitchRad = radians (wsServoPitchDeg wp)
      !armRad = radians (wsArmAngleDeg wp)
      !wingPitchRad = radians (wsWingPitchDeg wp)
      !hingeAxis = Vec3 (cos mountRad * cos servoPitchRad) (side * sin mountRad * cos servoPitchRad) (sin servoPitchRad)
      !u = side * stroke
      !sweep0 = mountRad + armRad
      -- Total SECTION sweep: the mount/arm yaw PLUS the outline's derived
      -- leading-edge sweep. The kestrel has sweep0 = 0; its SVG membrane
      -- outline is only MILDLY back-swept -- a ~40 deg shoulder over the first
      -- ~8% span, then ~1.5-6 deg over the rest of the handwing; the strong
      -- 24-36 deg figures belong to defaultBirdWing, NOT the kestrel, and the
      -- trailing edge sweeps FORWARD at the tip purely from chord taper.
      -- Previously that sweep entered only as a leading-edge TRANSLATION
      -- (spanLeadX), so the section frame stayed unswept and aeroelastic twist
      -- (which rotates about the SPAN axis) could never couple into dihedral.
      -- Sweeping the frame makes the bent+twisted surface's force vectors sit
      -- on the real geometry. Sign: washout (nose-down) on a back-swept wing
      -- tilts the normal OUTWARD = anhedral = anti-levelling (weak, sin~0.1).
      !sweepTotal = sweep0 + spanSweep station
      !mountPitchRad = servoPitchRad + wingPitchRad
      !foldHere = foldRad * foldBlend fraction
      !dihedralBase = spanDihed station + atan bendSlope - foldHere
      -- Legacy-compatible dihedral of the POSITION/bend-offset vectors
      -- (stroke scaled by cos mountRad * cos servoPitchRad about the body X axis):
      -- this is exactly the old geometry; for a yawed hinge the position
      -- itself follows the exact rotation while this scalar only orients the
      -- elastic bend offset and elastic velocity direction. The articulated
      -- wrist fold (droop) subtracts from the same dihedral angle, so the
      -- hand wing's position and bend offset follow the fold too.
      !dihedralApprox = stroke * cos mountRad * cos servoPitchRad + spanDihed station - foldHere
      -- Camber bias blends into the free membrane over 16% span â€” the exact
      -- withWingCamberBias envelope, applied to the cached station table
      -- instead of rebuilding the model per step.
      !sectionBase = spanSection station
      !camberBlend = let t = clamp 0 1 (fraction / 0.16) in t * t * (3 - 2 * t)
      !profile = if abs camberBias < 1e-12
                   then sectionBase
                   else sectionBase { spRestCamber = spRestCamber sectionBase + camberBlend * camberBias }
      !camberPrev = stripCamber old
      !aeroTwist = stripTwistAero old
      !bend = stripBendM old
      !bendSlope = stripBendSlope old
      -- Rest (pre-stroke) section frame: static arm yaw, then planform
      -- dihedral + bend slope about the neutral chord axis.
      !chordS = Vec3 (cos sweepTotal) (side * sin sweepTotal) 0
      !spanS = rotateX (side * dihedralBase) (Vec3 (-sin sweepTotal) (side * cos sweepTotal) 0)
      !normalS = rotateX (side * dihedralBase) (Vec3 0 0 1)
      !chordBase = rotateAxis u hingeAxis chordS
      !spanBase = rotateAxis u hingeAxis spanS
      !normalBase = rotateAxis u hingeAxis normalS
      -- Mount incidence, geometric twist and elastic twist rotate the local
      -- surface frame exactly once, about the stroke-rotated span axis.
      !ci = cos (incidenceRad + twist + aeroTwist + mountPitchRad)
      !si = sin (incidenceRad + twist + aeroTwist + mountPitchRad)
      !chordAxis = addVec (scaleVec ci chordBase) (scaleVec si normalBase)
      !normal    = addVec (scaleVec ci normalBase) (scaleVec (-si) chordBase)
      !spanAxis  = spanBase
      -- Galilean invariance: the strip flies through the LOCAL air — the
      -- body-origin wind MINUS the per-strip wind delta MINUS the wake-induced
      -- velocity. A uniform shift of the body velocity together with every
      -- strip's local air leaves the relative flow (and hence the forces)
      -- unchanged; the wake field is a genuine, spatially-varying air motion,
      -- so it redistributes lift without breaking that invariance.
      !velocity = addVec (bodyVelocityMS input)
                    (scaleVec (-1) (addVec (stripWindDelta old) (stripWakeVelocity old)))
      -- Use section velocity through air throughout (not a mixture of air
      -- velocity and body velocity). Drag must do negative work. The normal
      -- rotates with the flap; positive stroke raises BOTH wings.
      -- Aerodynamic centre sits at the quarter-chord, AFT of the shoulder
      -- hinge (the root LE is at x=0, chord runs aft, so AC x is negative).
      -- Placing the lift force at this lever arm gives the wing the nose-down
      -- static moment a real bird has; with the lift pinned at x=0 (the CG),
      -- the wing contributes no pitch moment and the tail downforce alone
      -- trims the bird nose-up regardless of CG slider position.
      -- Leading edge follows the SAME rigid rotation: streamwise planform
      -- offset (spanLeadX encodes the outline sweep) plus the spanwise radius,
      -- rotated about the yawed hinge axis, then the elastic bend offset along
      -- the stroke-rotated normal. The articulated wrist fold must pivot the
      -- HAND wing about the WRIST hinge (outboard of `wristFoldFraction`), not
      -- about the shoulder: the arm wing up to the wrist stays fixed, and only
      -- the outboard lever (radius - wristRadius) droops about the wrist pivot.
      -- Rotating the whole `radius` about the body X axis (the old
      -- `spanRest = rotateX (dihedral - foldHere)`) pivots the hand wing at the
      -- shoulder instead, so its force vectors translate downward while staying
      -- parallel instead of arcing around the wrist hinge.
      !spanRest0 = rotateX (side * spanDihed station) (Vec3 (-sin sweep0) (side * cos sweep0) 0)
      !wristRadius = wsShoulderM wp + wsSpanM wp * wristFoldFraction
      !outboard = radius - wristRadius
      !spanArm = if outboard > 0
                   then addVec (scaleVec wristRadius spanRest0)
                          (rotateX (-side * foldHere) (scaleVec outboard spanRest0))
                   else scaleVec radius spanRest0
      !rootHeight = wsRootHeightM wp
      !leadingEdge = addVec (Vec3 0 0 rootHeight)
                      (addVec (rotateAxis u hingeAxis
                                (addVec (scaleVec (-spanLeadX station) (Vec3 1 0 0))
                                        spanArm))
                              (scaleVec bend (rotateX (side * dihedralApprox) (Vec3 0 0 1))))
      !position = addVec leadingEdge (scaleVec (-0.25 * chord) chordAxis)
      -- Height is along WORLD up, expressed in this body basis. A banked or
      -- inverted wing must not receive the upright strip-height correction.
      !stripHeightM = dotVector position (bodyUpB input)
      !ge = groundEffectFactor (groundClearanceM input + stripHeightM) (2 * wsSpanM wp)
      -- Flap velocity is the wing surface's motion through the air about the
      -- shoulder hinge â€” the rigid stroke rotation rate about the TRUE yawed
      -- hinge axis: d/dt[R(u,Ã¢)Â·r] = uÌ‡Â·(Ã¢ Ã— r). It exists in BOTH flapping
      -- and glide: in glide a differential-dihedral (roll) command rotates the
      -- wing, so the surface genuinely sweeps through the air and RESISTS.
      -- That resistance, acting at the spanwise lever arm (position), is what
      -- rolls the fuselage â€” the fuselage/tail sit on the centreline and carry
      -- no roll lever arm. Power then reads FÂ·v = uÌ‡Â·Ã¢Â·(rÃ—F): the genuine
      -- generalized torque about the hinge, with no free lift or grip.
  in \rates deltaVelocity strokeRate _commonRate ->
  let flapVelocity = scaleVec (side * strokeRate)
                       (crossVec hingeAxis (addVec position (Vec3 0 0 (-rootHeight))))
      bendAngleRate = stripBendSlopeRate old / (1+bendSlope*bendSlope)
      bendAxis = rotateAxis u hingeAxis (Vec3 side 0 0)
      bendRotationVelocity = scaleVec bendAngleRate
        (crossVec bendAxis (scaleVec (-0.25*chord) chordAxis))
      elasticVelocity = addVec
        (scaleVec (stripBendRateMS old) (rotateX (side * dihedralApprox) (Vec3 0 0 1)))
        (scaleVec (-0.25*chord*stripTwistRateRadS old) normal)
      sectionVelocity = addVec deltaVelocity (addVec bendRotationVelocity (addVec elasticVelocity (addVec velocity (addVec (crossVec rates position) flapVelocity))))
      flapOmega = scaleVec (side*strokeRate) hingeAxis
      sectionOmega = addVec rates (addVec flapOmega
        (addVec (scaleVec bendAngleRate bendAxis)
                (scaleVec (-side*stripTwistRateRadS old) spanAxis)))
      dot (Vec3 a b c) (Vec3 d e f) = a*d + b*e + c*f
      chordVelocity = dot sectionVelocity chordAxis
      normalVelocity = dot sectionVelocity normal
      spanVelocity = dot sectionVelocity spanAxis
      planarSpeed = sqrt (chordVelocity * chordVelocity + normalVelocity * normalVelocity)
      safeSpeed = max 1.0e-6 planarSpeed
      totalSpeed = sqrt (planarSpeed * planarSpeed + spanVelocity * spanVelocity)
      cosSweep = planarSpeed / max 1.0e-6 totalSpeed
      sinSweep = clamp (-1) 1 (spanVelocity / max 1.0e-6 totalSpeed)
      -- Incidence, rest twist and load-driven elastic twist are already in
      -- the section frame. No phase-selected feathering or recovery assistance:
      -- the same relative flow and polar act in either stroke direction.
      alpha = atan2 (-normalVelocity) chordVelocity
      alphaEff = alpha - zeroLiftAngle camberPrev
      alphaDelta = alpha - stripPreviousAlpha old
      alphaRate = atan2 (sin alphaDelta) (cos alphaDelta) / dt
      reynolds = planarSpeed * chord / 1.48e-5
      stallAngle = radians (clamp 10 18 (16 - 1.4 * logBase 10 (max 1 (150000 / reynolds))))
      target = stallOnset dt chordVelocity normalVelocity planarSpeed (stripPreviousAlpha old) camberPrev chord
      -- Stall hysteresis: separation sets in fast (0.045 s), but reattachment
      -- is deliberately slower so a passing gust doesn't chatter the flow.
      -- 0.090 s, however, made a brief stall LINGER through several flap cycles:
      -- after a hard pull-up bled off speed, the wing stayed separated (no lift
      -- â†’ no pitch authority, elevated separated drag â†’ no net thrust) long
      -- after alpha had dropped back below stall. 0.060 s reattaches within ~1
      -- flap cycle while still smoothing genuine gust noise.
      separating = target > stripSeparation old
      tau = if separating then 0.045 else 0.060
      UnitInterval relaxed = relaxSeparation (Seconds dt) (Seconds tau)
                               (clamp01 (stripSeparation old)) (clamp01 target)
      -- Continuous LEV strength (0..1). A flapping wing's leading-edge vortex
      -- is NOT a lift-killer: it pins to the leading edge and sustains
      -- circulation beyond static stall. Two drivers, combined as a max so
      -- either lights the vortex:
      --   * static  -- |alphaEff| relative to stall (0 low, 1 at/above stall)
      --   * dynamic -- unsteady pitch/flap rate (forms even below static stall
      --     when the wing whips through incidence)
      -- Forms FAST (~1 chord of travel) and relaxes slower, so a passing
      -- stroke leaves a vortex that re-energises the next one.
      levStatic = clamp 0 1 ((abs alphaEff - 0.85 * stallAngle) / (0.15 * stallAngle))
      levDynamic = clamp 0 1 (abs (chord * alphaRate) / (1.5 * max 0.5 safeSpeed))
      -- Wake-driven LEV (mirrors stepStripMotion): the shed vortex sheet's
      -- UPWASH (negative normal component) feeds the LEV directly.
      levWake = clamp 0 1 (abs (dotVector (stripWakeVelocity old) normal) / (0.25 * max 0.5 safeSpeed))
      levTarget = clamp 0 1 (max levStatic (max levDynamic levWake))
      levRelax = 1 - exp (-dt / if levTarget > stripLevStrength old then 0.020 else 0.060)
      lev = clamp 0 1 (stripLevStrength old + levRelax * (levTarget - stripLevStrength old))
      -- Finite-aspect-ratio lift slope (Helmbold): a 3D wing of aspect ratio
      -- AR reaches 2Ï€Â·AR/(AR+2), not the 2D thin-airfoil 2Ï€. The missing part
      -- is the induced downwash â€” the same downwash charged again below as
      -- induced drag. Using 2Ï€ here double-counts it: lift reads too high AND
      -- the drag-due-to-lift ramps up on that inflated Cl. The 3D slope keeps
      -- the lift/drag relationship consistent. Ground proximity raises the
      -- EFFECTIVE aspect ratio (image wing): lift slope up and induced-drag
      -- factor down through the SAME AR â€” no free lift multiplier.
      effectiveAspect = aspectRatio * (1 + groundEffectAspectGain * ge)
      liftSlope = finiteWingLiftSlope effectiveAspect
      attachedCl = clamp (-1.9) 1.9 (liftSlope * alphaEff)
                   * (1 + spanLevGainMax * (- sinSweep) * (1 - effSeparation))
      -- Wagner indicial circulation response (Jones two-pole approximation).
      -- The Wagner function rises from phi(0)=1/2, NOT from zero: a step in
      -- downwash instantly establishes HALF the bound circulation, and only
      -- the other half grows as the starting vortex is shed. A single first-
      -- order lag from zero is therefore too slow -- it swallows the
      -- instantaneous half that gives pitch its fast, physically correct
      -- reaction (an already-circulating stream builds more circulation more
      -- readily -- the energy already in the stream feeds its own growth).
      -- Two deficiency poles (Jones): fast weight 0.335 at half-chord rate
      -- 0.3, slow weight 0.165 at half-chord rate 0.0455, i.e. chord-travel
      -- times tau_fast = c/(0.6*U), tau_slow = c/(0.091*U). The LEV and
      -- rotational terms keep their own faster dynamics. The memory poles are
      -- fixed during the implicit solve like the separation state; the
      -- instantaneous half still follows alpha and so stays in the Jacobian
      -- (that half IS the pitch stiffness).
      wagnerFastTau = clamp 0.005 0.12 (chord / (0.6 * max 0.5 safeSpeed))
      wagnerSlowTau = clamp 0.005 0.25 (chord / (0.091 * max 0.5 safeSpeed))
      circFast = relaxCamber dt wagnerFastTau (stripCircCl old) attachedCl
      circSlow = relaxCamber dt wagnerSlowTau (stripCircClSlow old) attachedCl
      circMemory = if implicitLoads
        then 0.335 * stripCircCl old + 0.165 * stripCircClSlow old
        else 0.335 * circFast + 0.165 * circSlow
      circClForce = 0.5 * attachedCl + circMemory
      -- Rotational circulation follows section pitch, not the difference of
      -- flow angle (which includes roll acceleration and gust acceleration).
      -- The latter duplicated added-air inertia and introduced timestep feedback.
      sectionPitchRate = -side * dot sectionOmega spanAxis
      rotationalCl = clamp (-0.65) 0.65 (rotationalLiftCoefficient * chord * sectionPitchRate / safeSpeed)
      -- Keep separation/LEV memory fixed during the implicit mechanical solve.
      -- Updating its discrete vortex gate at each trial velocity can leave no
      -- root at all. Advance that memory once in `next` after convergence.
      forceSeparation = if implicitLoads then stripSeparation old else relaxed
      levStrengthFrozen = if implicitLoads then stripLevStrength old else lev
      -- The LEV sustains circulation beyond static stall AND adds circulation:
      -- it suppresses the separation that would kill the attached lift, and
      -- multiplies what remains (the vortex IS extra bound circulation). This
      -- is the 2-4x amplification the owner measures on the power stroke; in
      -- steady attached cruise levStrength ~ 0 and the VLM-calibrated lift is
      -- untouched.
      effSeparation = forceSeparation * (1 - levSeparationSuppression * levStrengthFrozen)
      levGainFactor = 1 + levGainMax * levStrengthFrozen
      circulatoryCl = (1 - effSeparation) * circClForce * levGainFactor
      cl = circulatoryCl + rotationalCl
      -- Membrane loading follows the same local aerodynamic force applied
      -- to the mechanics.
      camberNext = relaxCamber dt (spMembraneTau profile) camberPrev
                    (membraneCamberTarget profile
                      (clamp (-12) 12 (dot aeroForce normal / max 1e-9 (q * area))))
      -- Induced drag is charged on the WHOLE effective circulation: attached,
      -- rotational (Kramer) and LEV lift all bend the same bound vortex sheet
      -- and shed the same trailing downwash, so none of them is free energy â€”
      -- the vortex lift pays ClÂ²/(Ï€eAR) here, and its separated-flow profile
      -- drag enters sideCd through the separation state. Ground effect then
      -- reduces this drag through the SAME effective aspect ratio that raised
      -- the slope (image vortex cancels downwash).
      inducedCd = inducedDragCoefficient effectiveAspect cl
      -- Skin friction and circulation drag are distinct from broadside
      -- pressure. Pressure reacts immediately to normal motion; stall memory
      -- must not make a newly rotating wing transparent to air.
      cd = surfaceSkinCd + inducedCd + separatedDragCd * forceSeparation
      -- Effective edge/membrane crossflow coefficient; shared by glide and flap.
      -- Attached spanwise flow over a thin plate is tangential: skin-level
      -- resistance (0.008) plus a margin for sweep/edge/corrugation effects.
      -- The separated increment is broadside (stalled plate), physically much
      -- larger. The attached value is the wing's sideslip/yaw-damping
      -- contribution; keeping it low keeps yaw agile.
      sideCd = 0.02 + 0.12 * forceSeparation
      area = chord * dr
      q = 0.5 * airDensity * planarSpeed * planarSpeed
      lift = q * area * cl
      drag = q * area * cd
      flowX = chordVelocity / safeSpeed
      flowZ = normalVelocity / safeSpeed
      -- Lift is orthogonal to section velocity, drag opposes it, including
      -- reverse flow. In particular a passive falling wing cannot add energy.
      -- Vector Kutta-Joukowski direction: local motion crossed with the
      -- consistently oriented bound-vortex axis. This includes sideways force
      -- from banking/bending and changes immediately with the apparent wind.
      -- No fixed body/world lift direction and no prescribed outward force.
      liftPart = scaleVec (lift / safeSpeed)
                   (crossVec sectionVelocity (scaleVec side spanAxis))
      profileDrag = scaleVec (-drag / safeSpeed)
                      (addVec (scaleVec chordVelocity chordAxis) (scaleVec normalVelocity normal))
      spanDrag = scaleVec (-0.5 * airDensity * area * sideCd * abs spanVelocity * spanVelocity) spanAxis
      leSuctionMag = leSuctionRecovery * (1 - effSeparation) * q * area * inducedCd
      leSuctionForce = scaleVec leSuctionMag
                         (addVec (scaleVec (-cosSweep) chordAxis)
                                 (scaleVec sinSweep spanAxis))
      -- Every strip sees complete local flow in glide and flap. No cross-wing
      -- positional spring: air does not retain a fixed bank/support plane.
      -- Non-circulatory added-air inertia is in the coupled mass solve.
      oldPatch = stripPressureField old
      -- Broadside pressure is a distributed surface traction, unlike bound
      -- circulation at the quarter chord. Integrate over the chord, sampling
      -- each point's actual velocity. Uniform pressure acts at midchord;
      -- rotation also creates a real resisting couple even when the centroid
      -- is stationary. Split at any zero of normal velocity: on each interval
      -- pressure is quadratic and its moment cubic, so two Gauss points give
      -- the exact integral without a minimum force or damping constant.
      pressureAt (s,w) =
        let offset=scaleVec ((0.25-s)*chord) chordAxis
            localVelocity=addVec sectionVelocity (crossVec sectionOmega offset)
            -- Quadrature weights integrate the traction; they must not change
            -- the physical strip length used by its low-Re pressure law.
            localForce=scaleVec (w*surfacePressure area (dot localVelocity normal)) normal
        in (localForce,crossVec offset localForce)
      pressureGradient=chord*dot (crossVec sectionOmega chordAxis) normal
      pressureZero=0.25+normalVelocity/pressureGradient
      pressureIntervals=if abs pressureGradient>1e-12 && pressureZero>0 && pressureZero<1
        then [(0,pressureZero),(pressureZero,1)] else [(0,1)]
      pressurePanels=map pressureAt
        [((a+b)/2+sign*(b-a)/(2*sqrt 3),(b-a)/2)
         | (a,b)<-pressureIntervals,sign<-[-1,1]]
      quadraticPressure=foldr (addVec . fst) zeroVec pressurePanels
      pressureCouple=foldr (addVec . snd) zeroVec pressurePanels
      -- Pure aerodynamic lift, no position-based modulation: a held
      -- differential must roll the bird through the wings' real tilted lift
      -- vectors, never through an invented counter-rotation gain.
      force = addVec quadraticPressure (addVec liftPart (addVec profileDrag (addVec spanDrag leSuctionForce)))
      aeroForce = force
      nextLoad = fieldLoad oldPatch + (1-exp(-dt/0.15))
                   * (magnitude liftPart + magnitude quadraticPressure - fieldLoad oldPatch)
      nextPatch = PressureField zeroVec (transportVector dt rates normal) nextLoad
      -- Explicit differencing of BODY acceleration as an added-mass force
      -- creates a delayed feedback loop at contacts. Omit this term until an
      -- implicit fluid/body inertia solve is available; do not clamp it into
      -- a fictitious 25 N source at every strip.
      cm0 = sectionPitchMomentCoeff camberPrev (spReflex profile)
      sectionPitchMoment = cm0 * q * chord * chord * dr
      -- Twist is driven by the SAME force at its actual quarter-chord lever,
      -- not a separate 2-4% chord coefficient. Otherwise the structure barely
      -- feathers even when the aerodynamic moment is large. This is the
      -- physical virtual-work load, not a compliance tuning parameter:
      -- multiplying only this torque breaks the force/moment energy balance.
      -- Positive strokeRate raises BOTH wings; it needs no extra side sign.
      leMoment = addVec pressureCouple
        (crossVec (addVec position (scaleVec (-1) leadingEdge)) force)
      sectionTwistMoment = -side * dot leMoment spanAxis + sectionPitchMoment
      sectionCouple = addVec pressureCouple (scaleVec (-side*sectionPitchMoment) spanAxis)
      sectionBendMoment = dot bendAxis (addVec
        (crossVec (addVec position (scaleVec (-1) leadingEdge)) force) sectionCouple)
      -- Section Cm is positive nose-up. With body +x forward,+y right,+z up,
      -- the axial +Y moment rotates the nose DOWN, so convert the sign here.
      -- Keep the scalar section moment in its original convention for twist.
      -- Every aerodynamic moment is the real force at the real lever arm
      -- Ï„ = r Ã— F about the body origin (the host shifts to the CG), plus the
      -- section couple. No pendulum term, no invented restoring torque: roll
      -- stability must come from dihedral effect, the side-force lever and
      -- the CG position â€” the geometry itself.
      moment = addVec (crossVec position force) sectionCouple
      -- SIGNED instantaneous mechanical power: âˆ’FÂ·v_flap â€” the rate at which
      -- the WING does work on the air. Positive = the wing drives the air
      -- (actuator input / elastic energy release); negative = the flow
      -- drives the wing (energy recovery â€” gusts, the upstroke sail).
      -- Clamping at zero hid the recovery half of the exchange; the elastic
      -- solver and the host must see the full signed power to audit the
      -- energy balance of the whole system.
      power = negate (dot force flapVelocity + dot sectionCouple flapOmega)
      dragDiag = addVec leSuctionForce
                   (addVec (scaleVec (-drag*flowX) chordAxis)
                     (addVec (scaleVec (-drag*flowZ) normal) spanDrag))
      -- The diagnostic decomposition must reconstruct the TOTAL force exactly
      -- (lift + drag + pressure): pressure carries the residuals.
      pressureDiag = addVec force (scaleVec (-1) (addVec liftPart dragDiag))
      next = old { stripSeparation = relaxed, stripPreviousAlpha = alpha
                 , stripPreviousNormalVelocity = normalVelocity, stripLevStrength = lev
                 , stripCircCl = circFast, stripCircClSlow = circSlow
                 , stripCamber = camberNext, stripPressureField = nextPatch
                 , stripPosition = position, stripNormal = normal
                 , stripLift = liftPart, stripPressure = pressureDiag
                 , stripDrag = dragDiag
                 , stripMoment = moment
                 , stripAirVelocity = sectionVelocity }
 in StripResult next force moment liftPart power sectionTwistMoment sectionBendMoment (position,chordAxis,spanAxis,normal,sectionVelocity,flapVelocity)

transportSeparation :: Double -> VehicleInput -> Double -> [Double] -> [StripResult] -> [StripResult]
transportSeparation _side input spanM sweeps results = zipWith3 update [0 ..] sweeps results
  where
    dt = stepSeconds input
    dr = spanM / fromIntegral stripCount
    count = length results
    separationAt i = stripSeparation . resultState $ results !! clampInt 0 (count - 1) i
    update i sweep result =
      let speed = max 0.05 (magnitude (bodyVelocityMS input))
          -- Strip indices always run root-to-tip, on both wings. Signed sweep therefore
          -- determines transport direction without an additional world-side sign.
          crossSpeed = unMetresPerSecond (crossflowBaseline 0.32 (Radians sweep)
                           (MetresPerSecond speed))
          upstream = if crossSpeed >= 0 then i - 1 else i + 1
          current = separationAt i
          courant = clamp 0 0.45 (abs crossSpeed * dt / dr)
          advected = 0.75 * courant * (separationAt upstream - current)
          diffusion = min 0.25 (0.0051046875 * dt / (dr*dr)) * (separationAt (i - 1) - 2 * current + separationAt (i + 1))
          newSeparation = clamp 0 1 (current + advected + diffusion)
          oldState = resultState result
      in result { resultState = oldState { stripSeparation = newSeparation } }

-- | Spanwise membrane-tension coupling: relax each strip's camber toward its
-- neighbours' mean. This is the spanwise continuity the per-strip
-- @membraneCamberTarget@ lacks — a local twist washes out a local Cl, and the
-- resulting camber gradient is smoothed into a continuous spanwise field the
-- way a tensioned membrane does. Same root-to-tip index convention as
-- @transportSeparation@, but symmetric (no sweep direction): the Laplacian form
-- conserves the mean camber, so it only redistributes billow. Runs as a
-- post-solve state update (the implicit elastic solve does not touch camber),
-- so it cannot perturb the roll/bend/twist Jacobian.
transportCamber :: Double -> VehicleInput -> [StripResult] -> [StripResult]
transportCamber _side input results = zipWith update [0 ..] results
 where
   dt = stepSeconds input
   count = length results
   camberAt i = stripCamber . resultState $ results !! clampInt 0 (count - 1) i
   couple = 1 - exp (-dt / membraneSpanCoupleTau)
   update i result =
     let c_i = camberAt i
         c_mean = 0.5 * (camberAt (i - 1) + camberAt (i + 1))
         newCamber = c_i + couple * (c_mean - c_i)
         oldState = resultState result
     in result { resultState = oldState { stripCamber = newCamber } }

-- | Solve bending and torsion against the pressure evaluated on the same
-- end-of-step surface. The former explicit, post-hinge update delayed elastic
-- velocity by one step and could add energy even with passive pressure.
-- Geometry/mass/stiffness come from the model's precomputed elasticity table;
-- only the per-step tip state and the trial-velocity closures are built here.
prepareStructure :: Double -> Double -> VehicleInput -> WingElasticTable -> WingShape -> [SpanStation] -> [StripState]
                 -> ((Double,Double), (Double,Double) -> [StripState],
                     (Double,Double) -> [StripResult] -> (Double,Double), StripResult -> StripResult)
prepareStructure side stroke input table wp stations old =
  let dt = stepSeconds input
      dr = etDr table
      bendShape = etBendShape table
      slopeShape = etSlopeShape table
      twistShape = etTwistShape table
      bendK = etBendK table
      twistK = etTwistK table
      bendMass = etBendMass table
      twistMass = etTwistMass table
      crossMass = etCrossMass table
      cb = etCb table
      ct = etCt table
      dotList a b = sum (zipWith (*) a b)
      tip = last old
      qb0 = stripBendM tip; qt0 = stripTwistAero tip
      vb0 = stripBendRateMS tip; vt0 = stripTwistRateRadS tip
      deform (vb,vt) = zipWith4 (\s b t slope -> s
        {stripBendM=b*(qb0+dt*vb), stripBendSlope=slope*(qb0+dt*vb)
        ,stripTwistAero=t*(qt0+dt*vt),stripBendRateMS=b*vb,stripTwistRateRadS=t*vt
        ,stripBendSlopeRate=slope*vb}) old bendShape twistShape slopeShape
      dihedrals = map spanDihed stations
      normalLoad f r =
        let a = stroke*cos(radians(wsMountAngleDeg wp))+f
        in (-side*sin a)*vy(resultForce r)+cos a*vz(resultForce r)
      residual (vb,vt) rs =
        let bendRotationLoad slope r = slope*resultBendMoment r
              / (1+(slope*(qb0+dt*vb))**2)
            fb=dotList bendShape (zipWith normalLoad dihedrals rs)
                 + sum(zipWith bendRotationLoad slopeShape rs)
            ft=dotList twistShape (map resultSectionMoment rs)
            rb=bendMass*(vb-vb0)+crossMass*(vt-vt0)+dt*(cb*vb+bendK*(qb0+dt*vb)-fb)
            rt=crossMass*(vb-vb0)+twistMass*(vt-vt0)+dt*(ct*vt+twistK*(qt0+dt*vt)-ft)
        in (rb/max 1e-12 bendMass,rt/max 1e-12 twistMass)
      finish r =
        let state=resultState r
            diagnostic=clamp 0 1 (0.5*abs(stripBendM state)/(0.10*wsSpanM wp)+0.5*abs(stripTwistAero state)/radians 15)
        in r {resultState=state {stripSpringLoad=relaxDeflection dt springLoadTau (stripSpringLoad state) diagnostic}}
  in ((vb0,vt0),deform,residual,finish)

zeroOutput :: Int -> VehicleOutput
zeroOutput flags = VehicleOutput zeroVec zeroVec 0 0 (-1) flags

zeroVec :: Vec3
zeroVec = Vec3 0 0 0
{-# INLINE zeroVec #-}

addVec :: Vec3 -> Vec3 -> Vec3
addVec (Vec3 ax ay az) (Vec3 bx by bz) = Vec3 (ax + bx) (ay + by) (az + bz)
{-# INLINE addVec #-}

scaleVec :: Double -> Vec3 -> Vec3
scaleVec scale (Vec3 ax ay az) = Vec3 (scale * ax) (scale * ay) (scale * az)
{-# INLINE scaleVec #-}

crossVec :: Vec3 -> Vec3 -> Vec3
crossVec (Vec3 ax ay az) (Vec3 bx by bz) =
  Vec3 (ay * bz - az * by) (az * bx - ax * bz) (ax * by - ay * bx)
{-# INLINE crossVec #-}

magnitude :: Vec3 -> Double
magnitude (Vec3 ax ay az) = sqrt (ax * ax + ay * ay + az * az)
{-# INLINE magnitude #-}

vecValues :: Vec3 -> [Double]
vecValues (Vec3 ax ay az) = [ax, ay, az]
{-# INLINE vecValues #-}

-- | Dot product of two body-frame vectors.
dotV :: Vec3 -> Vec3 -> Double
dotV (Vec3 ax ay az) (Vec3 bx by bz) = ax * bx + ay * by + az * bz
{-# INLINE dotV #-}

-- | Rodrigues rotation of @v@ about the unit axis @axis@ by angle @a@.
-- This is the single transform every wing vector (leading edge, chord, span,
-- normal) and every derived velocity follow â€” one rigid 3D motion.
rotateAxis :: Double -> Vec3 -> Vec3 -> Vec3
rotateAxis a axis v =
  let axial = scaleVec (dotV v axis) axis
      radial = addVec v (scaleVec (-1) axial)
      tangential = crossVec axis v
  in addVec (scaleVec (cos a) radial) (addVec axial (scaleVec (sin a) tangential))
{-# INLINE rotateAxis #-}

-- | Rotation about a unit axis with the cosine/sine PRE-COMPUTED. The wing
-- hinge rotation (@rotateAxis u hingeAxis@) uses the same angle @u@ for every
-- strip and every trial velocity, so hoisting its trig out of the per-trial
-- strip path removes a sin/cos pair per call with no change in result.
rotateByCosSin :: Double -> Double -> Vec3 -> Vec3 -> Vec3
rotateByCosSin ca sa axis v =
  let axial = scaleVec (dotV v axis) axis
      radial = addVec v (scaleVec (-1) axial)
      tangential = crossVec axis v
  in addVec (scaleVec ca radial) (addVec axial (scaleVec sa tangential))
{-# INLINE rotateByCosSin #-}

-- | Rotation about the body X axis (parallel flapping / planform dihedral).
rotateX :: Double -> Vec3 -> Vec3
rotateX a = rotateAxis a (Vec3 1 0 0)
{-# INLINE rotateX #-}

vx, vy, vz :: Vec3 -> Double
vx (Vec3 value _ _) = value
vy (Vec3 _ value _) = value
vz (Vec3 _ _ value) = value
{-# INLINE vx #-}
{-# INLINE vy #-}
{-# INLINE vz #-}

finite :: Double -> Bool
finite value = not (isNaN value || isInfinite value)

clamp :: Ord a => a -> a -> a -> a
clamp low high = max low . min high

clampInt :: Int -> Int -> Int -> Int
clampInt = clamp

smoothStep :: Double -> Double -> Double -> Double
smoothStep edge0 edge1 value =
  let amount = clamp 0 1 ((value - edge0) / max 1.0e-9 (edge1 - edge0))
  in amount * amount * (3 - 2 * amount)

radians :: Double -> Double
radians degrees = degrees * pi / 180

firstIndex :: (a -> Bool) -> [a] -> Int
firstIndex predicate = go 0
  where
    go _ [] = -1
    go index (value : rest)
      | predicate value = index
      | otherwise = go (index + 1) rest