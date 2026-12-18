{-# LANGUAGE DerivingStrategies #-}
{-# LANGUAGE StrictData #-}

-- | Gearbox-motor propulsion: the sibling of the servo actuator (see
-- 'Born2Flap.Math.Servo'). A servo is a per-wing position tracker with two
-- degrees of freedom; a gearbox is ONE outrunner motor/gearbox spinning a
-- crank that flaps BOTH wings on a fixed linkage. The two are a first-class
-- physical difference — 'PropulsionType' — not a rename.
--
-- The motor is specified in *rotor space* (the physical outrunner) and mapped
-- to *crank space* (post-gearbox, at flap-frequency scale) through the gear
-- ratio. A DC motor's torque-speed curve is a straight line: torque falls from
-- stall to zero at the no-load speed, and both endpoints scale with terminal
-- voltage (battery sag weakens the drive). The gear ratio transforms
--   crank speed   = rotor speed / ratio
--   crank torque  = rotor torque · ratio
--   crank inertia = rotor inertia · ratio²
-- so a taller reduction buys torque and flywheel smoothness at the cost of
-- cadence. The crank converts rotation to flap via
-- @flap = centre + amplitude·sin(θ)@, and work conservation dictates the
-- reflected load: @τ_crank = τ_hinge · d(flap)/dθ@.
--
-- The outrunner's rotor is a genuine flywheel. Because the reflected hinge
-- load varies over the stroke (it vanishes where @d(flap)/dθ = 0@), the rotor
-- accelerates through the lightly-loaded parts of the stroke and its stored
-- energy carries the crank through the loaded peaks — the resonant speed boost
-- an outrunner gives, acting like a spring against the flap cadence.
module Born2Flap.Math.Motor
  ( PropulsionType(..)
  , MotorSpec(..)
  , defaultMotorSpec
  , motorPresets
  , GearboxConfig(..)
  , defaultGearboxConfig
  , motorNoLoadRotorRadS
  , motorNoLoadCrankRadS
  , motorStallTorque
  , motorCrankInertia
  , motorTorqueAtSpeed
  , motorCurrentForTorque
  , motorNoLoadCrankAtVoltage
  , motorStallTorqueAtVoltage
  , motorEquilibriumSpeed
  , motorMechanicalTauS
  ) where

-- | The first-class propulsion axis. Servo = two actuators, in-flight
-- amplitude/dihedral control. Gearbox = one motor, both wings on one crank,
-- amplitude + dihedral fixed at the flight desk, control via tail only.
data PropulsionType = ServoPropulsion | GearboxPropulsion
  deriving stock (Eq, Show)

-- | An outrunner motor + gearbox specification. Rotor-space electrical
-- endpoints plus the reduction ratio that reflects them into crank space.
data MotorSpec = MotorSpec
  { motorName                  :: !String
  , motorKv                    :: !Double  -- ^ no-load speed constant [RPM per volt]
  , motorStallTorqueNm         :: !Double  -- ^ rotor stall torque at reference voltage [N·m]
  , motorStallCurrentA         :: !Double  -- ^ rotor stall current at reference voltage [A]
  , motorRotorInertia          :: !Double  -- ^ outrunner rotor flywheel [kg·m²]
  , motorReferenceVoltage      :: !Double  -- ^ nominal pack voltage (7.4 = 2S LiPo)
  , motorGearRatio             :: !Double  -- ^ reduction: crank = rotor / ratio (≥ 1)
  } deriving stock (Eq, Show)

-- | Default gearbox motor: a small outrunner geared down ~8:1 to flap the
-- wings at up to ~30 Hz unloaded. Stall torque/current are provisional until a
-- real motor is measured.
defaultMotorSpec :: MotorSpec
defaultMotorSpec = MotorSpec
  { motorName = "2204 outrunner"
  , motorKv = 2300.0                     -- ~2300 RPM/V (no-load)
  , motorStallTorqueNm = 0.09
  , motorStallCurrentA = 10.5
  , motorRotorInertia = 6.0e-6
  , motorReferenceVoltage = 7.4
  , motorGearRatio = 8.0
  }

-- | Selectable outrunner presets. Each differs in rotor speed, torque and
-- flywheel inertia — the three dials that trade cadence against authority.
-- (Kept in sync with the C++ 'FMotorPreset' table the flight desk enumerates.)
motorPresets :: [MotorSpec]
motorPresets =
  [ MotorSpec "1806 micro outrunner"  2700.0 0.06  9.0 4.0e-6  7.4   8.0
  , MotorSpec "2204 outrunner"        2300.0 0.09 10.5 6.0e-6  7.4   8.0
  , MotorSpec "2206 outrunner"        2100.0 0.13 13.5 9.0e-6  7.4   8.0
  , MotorSpec "2306 heavy outrunner"  1800.0 0.20 18.0 14.0e-6 7.4   8.0
  , MotorSpec "2814 outrunner"         900.0 0.35 22.0 40.0e-6 14.8 20.0
  , MotorSpec "3508 outrunner"         700.0 0.60 30.0 90.0e-6 14.8 30.0
  , MotorSpec "4215 outrunner"         450.0 1.00 40.0 200.0e-6 22.2 40.0
  , MotorSpec "5010 giant outrunner"   320.0 1.60 55.0 400.0e-6 22.2 60.0
  ]

-- | Fixed crank geometry: amplitude and dihedral are set once at the flight
-- desk and do NOT change in flight (no position servo).
data GearboxConfig = GearboxConfig
  { gbxAmplitudeDeg :: !Double  -- ^ fixed flap amplitude (half-stroke) [deg]
  , gbxDihedralDeg  :: !Double  -- ^ fixed stroke centre / dihedral [deg]
  } deriving stock (Eq, Show)

defaultGearboxConfig :: GearboxConfig
defaultGearboxConfig = GearboxConfig
  { gbxAmplitudeDeg = 35
  , gbxDihedralDeg = 0
  }

-- | Rotor no-load speed at a terminal voltage [rad/s]. Below a 4 V cutoff the
-- motor is dead (mirrors the servo cutoff).
motorNoLoadRotorRadS :: MotorSpec -> Double -> Double
motorNoLoadRotorRadS motor voltage
  | voltage <= 4.0 = 0
  | otherwise = motorKv motor * voltage * (2 * pi / 60)

-- | Crank no-load speed at a terminal voltage [rad/s] (rotor geared down).
motorNoLoadCrankRadS :: MotorSpec -> Double -> Double
motorNoLoadCrankRadS motor voltage =
  motorNoLoadRotorRadS motor voltage / motorGearRatio motor

-- | Crank stall torque at a terminal voltage [N·m] (rotor torque geared up).
motorStallTorque :: MotorSpec -> Double -> Double
motorStallTorque motor voltage
  | voltage <= 4.0 = 0
  | otherwise = motorStallTorqueNm motor * voltage / motorReferenceVoltage motor
              * motorGearRatio motor

-- | Reflected crank inertia: the rotor flywheel through the gear ratio².
-- This is the spring that makes the outrunner resonate with the flap cadence.
motorCrankInertia :: MotorSpec -> Double
motorCrankInertia motor =
  motorRotorInertia motor * motorGearRatio motor * motorGearRatio motor

-- | DC torque-speed line in crank space: torque available at a given crank
-- speed [rad/s]. Positive speed → positive torque down to zero at no-load;
-- beyond no-load the back-EMF limits it to zero (no regeneration modelled).
motorTorqueAtSpeed :: MotorSpec -> Double -> Double -> Double
motorTorqueAtSpeed motor voltage omega
  | omega <= 0 = max 0 (motorStallTorque motor voltage)
  | otherwise =
      let w0 = motorNoLoadCrankRadS motor voltage
      in if w0 <= 0 then 0
         else max 0 (motorStallTorque motor voltage * (1 - omega / w0))

-- | Motor current for a demanded crank torque [A]. Torque is proportional to
-- current through the gear ratio: I = τ_crank · Istall / τstall_crank.
motorCurrentForTorque :: MotorSpec -> Double -> Double -> Double
motorCurrentForTorque motor voltage torque
  | motorStallTorqueNm motor <= 0 = 0
  | otherwise = abs torque * motorStallCurrentA motor
              * motorReferenceVoltage motor
              / max 0.01 (motorStallTorque motor voltage)

-- | Linear (cutoff-free) voltage-scaled crank no-load speed [rad/s]. The ESC
-- throttle scales the terminal voltage, so the no-load speed is linear in the
-- commanded voltage. Distinct from 'motorNoLoadCrankRadS', which models a dead
-- battery with a 4 V floor — that floor would otherwise read as a ~half-stick
-- dead-zone on a throttle that is supposed to command speed continuously.
motorNoLoadCrankAtVoltage :: MotorSpec -> Double -> Double
motorNoLoadCrankAtVoltage motor voltage =
  motorKv motor * max 0 voltage * (2 * pi / 60) / motorGearRatio motor

-- | Linear (cutoff-free) voltage-scaled crank stall torque [N·m], the torque
-- authority the motor can oppose the reflected wing load with at a commanded
-- voltage (ESC duty × pack voltage).
motorStallTorqueAtVoltage :: MotorSpec -> Double -> Double
motorStallTorqueAtVoltage motor voltage =
  motorStallTorqueNm motor * max 0 voltage / motorReferenceVoltage motor
    * motorGearRatio motor

-- | Equilibrium crank speed of a DC motor against a reflected load, given the
-- (already voltage-scaled) no-load speed and stall torque. The torque-speed
-- curve is a straight line: @tau = stall · (1 − ω/noLoad)@. A load at or below
-- zero is assisting/light → the crank free-spins to no-load; a load at or above
-- stall → the crank stalls; between, the speed sags to the line's root.
motorEquilibriumSpeed :: Double -> Double -> Double -> Double
motorEquilibriumSpeed noLoad stall loadTorque
  | noLoad <= 0 || stall <= 0 = 0
  | loadTorque <= 0 = noLoad
  | loadTorque >= stall = 0
  | otherwise = noLoad * (1 - loadTorque / stall)

-- | DC mechanical time constant (flywheel lag) [s]: @τ_m = J_crank · ω0 / τ_stall@.
-- Clamped so a near-stall (tiny stall torque) cannot freeze the integration.
motorMechanicalTauS :: MotorSpec -> Double -> Double -> Double
motorMechanicalTauS motor noLoad stall =
  max 1.0e-4 (min 0.5 (motorCrankInertia motor * noLoad / max 1.0e-6 stall))