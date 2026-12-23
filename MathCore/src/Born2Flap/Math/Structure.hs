{-# LANGUAGE DerivingStrategies #-}
{-# LANGUAGE StrictData #-}

-- | Spanwise structural properties + cantilever-beam integration for 3D
-- aeroelastic bending.
--
-- This is the *structural* complement of the @Section@ membrane model. Where
-- @SectionProfile@ describes how a section cups deeper under chordwise load,
-- @StructureProfile@ describes how the whole wing bends and twists out of
-- plane under the aerodynamic loads. Together they turn the rigid outline into
-- a flexible wing whose shape in 3D is a *consequence* of its design and its
-- current loading — a bird, butterfly, dragonfly or pterosaur only differ by
-- these per-station numbers.
--
-- The model is a root-clamped Euler–Bernoulli cantilever, integrated
-- discretely along the span:
--
--   * __flap bending__ (out of plane) — vertical force per strip accumulates
--     into a bending moment, moment ∕ stiffness gives curvature, curvature is
--     integrated twice from the clamped root into deflection and slope.
--
--   * __torsion__ — the outboard sectional pitching moment (camber/reflex
--     nose-down moment) accumulates into a torque, torque ∕ torsional
--     stiffness gives twist rate, integrated once from the clamped root.
--
-- Static compliance supplies reduced bend/twist mode shapes. Vehicle integrates
-- their coupled structural and added-air inertia, stiffness and damping.
--
-- The structure is carried as an OPEN-ENDED LIST of 'Spar' records inside the
-- 'SparInventory' — the per-model "carbon rods" configuration. Each spar has
-- its own diameter (thickness), physical length, chordwise lever arm and
-- spanwise extent, so a wing can have any number of spars and every bird can
-- have a genuinely individual structure. The solver derives every stiffness
-- from that list, never from a hard-coded constant.
module Born2Flap.Math.Structure
  ( StructureProfile(..)
  , SparKind(..)
  , Spar(..)
  , SparInventory(..)
  , kestrelSpars
  , kestrelSparList
  , scaleSpars
  , armStructure
  , handStructure
    -- * Cantilever beam integration
  , integrateFlapBeam
  , integrateTwist
    -- * Tension-membrane twist (unbraced wing)
  , solveTridiagonal
  , membraneTwistShape
    -- * Rate-independent wing elasticity table
  , WingElasticTable(..)
  , mkWingElasticTable
    -- * Relaxation
  , relaxDeflection
  , softSaturate
  , stepElasticMode
  , stepCoupledElasticModes
    -- * Spanwise spar stiffness
  , sparBendEI
  , sparTorsionGJ
  , sparBraceGJ
  , sparBendEISpanwise
  , sparTwistGJSpanwise
  ) where

import Data.Maybe (listToMaybe)
import Data.List (zipWith4)

-- | Implicit midpoint integration of m*q'' + c*q' + k*q = load.
-- At zero damping it conserves the quadratic elastic/kinetic energy; positive
-- damping dissipates energy. No oscillator phase or flap-frequency forcing.
stepElasticMode :: Double -> Double -> Double -> Double -> Double -> Double -> Double
                -> (Double, Double)
stepElasticMode dt mass stiffness damping load position velocity
  | dt <= 0 = (position,velocity)
  | otherwise =
      let m=max 1e-12 mass; k=max 0 stiffness; c=max 0 damping
          nextVelocity=((m-c*dt/2-k*dt*dt/4)*velocity + dt*(load-k*position))
                        /(m+c*dt/2+k*dt*dt/4)
      in (position+dt*(velocity+nextVelocity)/2,nextVelocity)

-- | Bending/torsion share chordwise mass: LE translation and pitch cannot
-- be integrated as unrelated oscillators. Symmetric mass matrix, diagonal
-- material stiffness/damping; implicit midpoint preserves the energy identity.
stepCoupledElasticModes :: Double -> (Double,Double,Double) -> (Double,Double)
                        -> (Double,Double) -> (Double,Double) -> (Double,Double)
                        -> (Double,Double) -> ((Double,Double),(Double,Double))
stepCoupledElasticModes dt (mb,mbt,mt) (kb,kt) (cb,ct) (fb,ft) (qb,qt) (vb,vt)
  | dt<=0 = ((qb,qt),(vb,vt))
  | otherwise =
      let ab=mb+cb*dt/2+kb*dt*dt/4
          at=mt+ct*dt/2+kt*dt*dt/4
          rb=(mb-cb*dt/2-kb*dt*dt/4)*vb+mbt*vt+dt*(fb-kb*qb)
          rt=mbt*vb+(mt-ct*dt/2-kt*dt*dt/4)*vt+dt*(ft-kt*qt)
          det=ab*at-mbt*mbt
          wb=(at*rb-mbt*rt)/det
          wt=(ab*rt-mbt*rb)/det
      in ((qb+dt*(vb+wb)/2,qt+dt*(vt+wt)/2),(wb,wt))

-- | Per-station structural material of one spanwise station.
data StructureProfile = StructureProfile
  { stBendEI   :: !Double  -- ^ flap bending stiffness @EI@ [N·m²]
  , stTwistGJ  :: !Double  -- ^ torsional stiffness @GJ@ [N·m²]
  , stTauBend  :: !Double  -- ^ bending relaxation time constant [s]
  , stTauTwist :: !Double  -- ^ torsion relaxation time constant [s]
  } deriving stock (Eq, Show)

-- | Structural role of a spar: how its stiffness is computed and what it
-- resists.
data SparKind
  = SparMain   -- ^ longitudinal (leading-edge) spar: carries flap bending EI and its own torsion GJ
  | SparBrace  -- ^ chordwise/diagonal brace: its cantilever bending resists section twist
  deriving stock (Eq, Show)

-- | A single spar (carbon rod) of the wing. A wing is an *arbitrary list* of
-- these, each with its own diameter (thickness), physical length, chordwise
-- lever arm and spanwise extent. This is the "individual wing" primitive: add
-- a spar to the list, or give a bird its own list, and the beam integrator
-- follows — no solver code changes and no magic constants.
data Spar = Spar
  { spName     :: !String  -- ^ identifier (e.g. @"inner main"@, @"mid chord"@)
  , spKind     :: !SparKind
  , spDiameter :: !Double  -- ^ rod diameter (thickness) [m]
  , spLengthM  :: !Double  -- ^ physical rod length [m]
  , spLeverM   :: !Double  -- ^ chordwise moment arm [m] (braces only; 0 for main spars)
  , spRootFrac :: !Double  -- ^ span fraction [0..1] where this spar begins carrying load
  , spTipFrac  :: !Double  -- ^ span fraction [0..1] where this spar stops (half-open)
  } deriving stock (Eq, Show)

-- | Physical spar inventory of one membrane wing — the model-specific "carbon
-- rods" configuration, now an open-ended list. The solver derives every
-- stiffness from the list, so a different bird is a different list, never a new
-- code path.
data SparInventory = SparInventory
  { siYoungsModulus :: !Double  -- ^ carbon rod Young's modulus [Pa] (bending)
  , siShearModulus  :: !Double  -- ^ carbon rod shear modulus [Pa] (torsion)
  , siBendScale     :: !Double  -- ^ out-of-plane bending calibration (stressed-skin/truss)
  , siTwistScale    :: !Double  -- ^ torsional calibration
  , siMembraneGJ    :: !Double  -- ^ tensioned-membrane baseline torsional stiffness [N·m²]
  , siBraceScale    :: !Double  -- ^ braced arm-wing torsional calibration
  , siDampingRatio  :: !Double  -- ^ modal damping ratio of the bend/twist modes (carbon film ~0.02, foam ~0.05)
  , siRootRigidFrac :: !Double  -- ^ span fraction [0..1] rigidly attached at the waist: inboard twist suppressed
  , siRootRigidGain :: !Double  -- ^ twist-stiffness multiplier inboard of the waist attachment (1 = none)
  , siSpars         :: ![Spar]  -- ^ the spars (main + braces), any number
  } deriving stock (Eq, Show)

-- | The kestrel carbon-rod inventory. Material: pultruded carbon rod,
-- E = 135 GPa (bending), G = 5 GPa (shear). Solid round section:
-- I = π·d⁴/64, J = π·d⁴/32.
--
-- Layout (kestrelwing.svg), on a 0.55 m half-span:
--
--   inner main spar  Ø 2.0 mm, 222 mm — root → elbow (inboard leading edge)
--   outer main spar  Ø 1.6 mm, 310 mm — elbow → tip  (outboard leading edge)
--   diagonal brace   Ø 0.8 mm, 213 mm — LE→TE truss, resists twist (inner wing)
--   mid-chord brace  Ø 0.8 mm, 177 mm — chordwise brace: keeps the section
--                                          open/flat, resists twist (inner wing)
--
-- A membrane wing is far stiffer out of plane than a bare rod: the tensioned
-- membrane acts as a stressed skin and the diagonal brace trusses the leading
-- edge, so *bending* is stiff and the spar flexes only slightly. *Torsion* is
-- the opposite — the only resistance is the braces' own bending, so the hand
-- wing washes out freely under the nose-down pitching moment. The two are
-- therefore calibrated independently (bend scale vs twist scale).
kestrelSpars :: SparInventory
kestrelSpars = SparInventory
  { siYoungsModulus = 135e9
  , siShearModulus  = 5e9
    -- Effective stressed-skin calibration, independent in bending and torsion.
    -- ONE global carbon calibration shared by all birds (kestrel + raven +
    -- prototype + kestrel-light + turtle); manta overrides it for its foam
    -- membrane. Correct physical rod diameters live in kestrelSparList.
    -- Deformation is solved dynamically, without an angle clamp.
    , siBendScale     = 1.65   -- softer bend: engage earlier, deeper flex (bounded by softSaturate)
    , siTwistScale    = 0.40   -- softer torsion: earlier washout (bounded by softSaturate)
    , siMembraneGJ    = 1.0e-2
    , siBraceScale    = 0.4
    , siDampingRatio  = 0.095  -- damped recoil: alive but flutter-resistant with the softer springs
    , siRootRigidFrac = 0.0    -- no waist attachment (bird wing braces the section instead)
    , siRootRigidGain = 1.0
  , siSpars         = kestrelSparList
  }

-- | The kestrel's individual spar list. The inner/outer main spars splice at
-- the fraction where the inner spar's 222 mm length ends on the 0.55 m
-- half-span; the two braces only brace the inner wing up to that splice.
kestrelSparList :: [Spar]
kestrelSparList =
  let spliceFrac = 222e-3 / 0.55  -- ≈ 0.4036
  in [ Spar "inner main" SparMain  2.0e-3 222e-3 0.0 0.0      spliceFrac
     , Spar "outer main" SparMain  1.6e-3 310e-3 0.0 spliceFrac 1.0
     , Spar "diagonal"   SparBrace 0.8e-3 213e-3 211e-3 0.0 spliceFrac
     , Spar "mid chord"  SparBrace 0.8e-3 177e-3 171e-3 0.0 spliceFrac
     ]

-- | Scale a spar inventory by a geometric factor @s@ (structural similarity):
-- every rod diameter, length and lever arm scale by @s@, the tensioned-membrane
-- baseline torsional stiffness scales by @s⁴@, and the dimensionless
-- calibration gains (bend/twist/brace) are unchanged. Spanwise extents are
-- fractions, so they are invariant under scaling. Use this to derive a
-- geometrically-similar bird; for a truly individual wing, build the 'Spar'
-- list directly (see 'kestrelSparList').
scaleSpars :: Double -> SparInventory -> SparInventory
scaleSpars s inv = inv
  { siSpars      = map scaleOne (siSpars inv)
  , siMembraneGJ = siMembraneGJ inv * s * s * s * s
  }
  where
    scaleOne sp = sp
      { spDiameter = spDiameter sp * s
      , spLengthM  = spLengthM sp * s
      , spLeverM   = spLeverM sp * s
      }

-- | Bending stiffness @EI@ [N·m²] of a solid round carbon rod of diameter @d@.
sparBendEI :: SparInventory -> Double -> Double
sparBendEI inv d = siYoungsModulus inv * pi * d ^ 4 / 64

-- | Torsional stiffness @GJ@ [N·m²] of a solid round carbon rod of diameter @d@.
sparTorsionGJ :: SparInventory -> Double -> Double
sparTorsionGJ inv d = siShearModulus inv * pi * d ^ 4 / 32

-- | Is a spar carrying load at this span fraction? Half-open @[root, tip)@, so
-- spliced main spars never double-count at their shared boundary.
sparActiveAt :: Spar -> Double -> Bool
sparActiveAt s frac = frac >= spRootFrac s && frac < spTipFrac s

-- | Main (leading-edge) spars only.
mainSpars :: SparInventory -> [Spar]
mainSpars inv = [ s | s <- siSpars inv, spKind s == SparMain ]

-- | Brace (chordwise/diagonal) spars only.
braceSpars :: SparInventory -> [Spar]
braceSpars inv = [ s | s <- siSpars inv, spKind s == SparBrace ]

-- | Diameter of the root-anchored (inboard) main spar, if any.
inboardMainDiameter :: SparInventory -> Double
inboardMainDiameter inv =
  maybe 0 spDiameter (listToMaybe [ s | s <- mainSpars inv, spRootFrac s <= 0 ])

-- | Diameter of the tip-reaching (outboard) main spar, if any.
outboardMainDiameter :: SparInventory -> Double
outboardMainDiameter inv =
  maybe 0 spDiameter (listToMaybe [ s | s <- mainSpars inv, spTipFrac s >= 1 ])

-- | Spanwise flap-bending stiffness [N·m²]: the bend calibration times the sum
-- of every active main spar's EI. Braces do not contribute to flap bending.
sparBendEISpanwise :: SparInventory -> Double -> Double
sparBendEISpanwise inv frac =
  siBendScale inv * sum [ sparBendEI inv (spDiameter s) | s <- mainSpars inv, sparActiveAt s frac ]

-- | A brace's effective torsional stiffness [N·m²]: it resists the trailing
-- edge swinging under twist by bending as a cantilever.
sparBraceGJ :: SparInventory -> Spar -> Double
sparBraceGJ inv s =
  let rotationalK = 3 * sparBendEI inv (spDiameter s) / (spLengthM s ^ 3) * (spLeverM s ^ 2)
      spanM = maximum (0 : [spLengthM main / max 1e-9 (spTipFrac main-spRootFrac main)
                           | main <- mainSpars inv])
      coveredSpan = spanM * max 0 (spTipFrac s-spRootFrac s)
  -- k_theta is Nm/rad. Its equivalent distributed GJ is k_theta * length,
  -- not k_theta itself. This is a homogenized brace, not a full truss FEM.
  in rotationalK * coveredSpan

-- | Spanwise torsional stiffness [N·m²]: the tensioned membrane (whole wing),
-- plus the active main spars' own torsion and the active braces' bending
-- resistance. Outboard only the membrane + the thin hand-wing rod remain, so
-- the hand wing washes out under the nose-down pitching moment without folding.
sparTwistGJSpanwise :: SparInventory -> Double -> Double
sparTwistGJSpanwise inv frac =
  let base = siTwistScale inv *
        ( siMembraneGJ inv
        + sum [ sparTorsionGJ inv (spDiameter s) | s <- mainSpars inv, sparActiveAt s frac ]
        + siBraceScale inv * sum [ sparBraceGJ inv s | s <- braceSpars inv, sparActiveAt s frac ]
        )
      -- Pterosaur waist attachment: inboard of the waist the membrane is
      -- anchored at the body AND the waist, so that section is rigidly held and
      -- cannot twist. The gain suppresses inboard torsion so the twist mode stays
      -- flat there and concentrates outboard (free hind edge, held only at the
      -- knee/ankle).
      rigidGain = if frac < siRootRigidFrac inv then siRootRigidGain inv else 1.0
  in rigidGain * base

-- | Bird armwing (inboard inner wing): root-anchored main spar + the braces.
-- Stiff in bending, moderately stiff in torsion (the diagonal + mid-chord
-- braces resist the section twisting).
armStructure :: SparInventory -> StructureProfile
armStructure inv = StructureProfile
  { stBendEI = siBendScale inv * sparBendEI inv (inboardMainDiameter inv)
  , stTwistGJ = siTwistScale inv *
      ( sparTorsionGJ inv (inboardMainDiameter inv)
      + siBraceScale inv * sum [ sparBraceGJ inv s | s <- braceSpars inv ]
      + siMembraneGJ inv )
  , stTauBend = 0.05
  , stTauTwist = 0.05
  }

-- | Bird handwing (outboard hand wing): tip-reaching main spar, no braces —
-- so it is much softer in torsion, the source of washout-under-load.
handStructure :: SparInventory -> StructureProfile
handStructure inv = StructureProfile
  { stBendEI = siBendScale inv * sparBendEI inv (outboardMainDiameter inv)
  , stTwistGJ = siTwistScale inv * (sparTorsionGJ inv (outboardMainDiameter inv) + siMembraneGJ inv)
  , stTauBend = 0.07
  , stTauTwist = 0.07
  }

-- | Modal damping ratio for the wing's bending/torsion elastic coordinates.
-- Now carried per-inventory as 'siDampingRatio': 0.08 = glassfibre-like
-- (absorbing, damped recoil); 0.02 = carbon-film-like (fast, energetic
-- snap-back with more overshoot and ring); 0.05 = closed-cell foam (Orcon,
-- damped, flutter-resistant). A material difference, so it lives with the
-- spars rather than as a global constant.

-- | Rate-independent wing elasticity: mode shapes, generalized masses,
-- stiffnesses and damping for one wing at a fixed strip count. Precomputed
-- once per 'Born2Flap.Math.Model.WingModel'; the per-step solver reads only
-- this table. The former per-step beam/twist integration (re-sorting and
-- re-interpolating the outline per physics step) dominated the frame cost.
data WingElasticTable = WingElasticTable
  { etDr          :: !Double     -- ^ strip width [m]
  , etBendShape   :: ![Double]   -- ^ normalized flap-bend mode shape (root→tip)
  , etSlopeShape  :: ![Double]   -- ^ normalized bend-slope mode shape
  , etTwistShape  :: ![Double]   -- ^ normalized torsion mode shape
  , etWeights     :: ![Double]   -- ^ strip area fraction (sums to 1)
  , etBendK       :: !Double     -- ^ generalized bend stiffness [N/m]
  , etTwistK      :: !Double     -- ^ generalized twist stiffness [Nm/rad]
  , etBendMass    :: !Double     -- ^ generalized bend mass [kg]
  , etTwistMass   :: !Double     -- ^ generalized twist inertia [kg·m²]
  , etCrossMass   :: !Double     -- ^ bend/twist inertial coupling
  , etCb          :: !Double     -- ^ bend modal damping coefficient
  , etCt          :: !Double     -- ^ twist modal damping coefficient
  , etFlapTwistGain :: !Double   -- ^ free-trailing-edge flap-twist lag [s] (0 = braced TE)
  , etTwistLimit  :: !Double     -- ^ hard twist cap [rad]
  , etTwistSoftFrac :: !Double   -- ^ soft-range fraction of the hard cap (hardening onset)
  } deriving stock (Eq, Show)

-- | Build the elasticity table from the spar inventory and the resampled
-- strip chords. @refMass@ is the reference wing mass [kg], @rho@ the air
-- density [kg/m³] (added-air entrainment), @spanM@ the half-span [m] and
-- @n@ the strip count.
mkWingElasticTable
  :: SparInventory -> Double -> Double -> [Double] -> Double -> Int
  -> WingElasticTable
mkWingElasticTable inv refMass rho chords spanM n =
  let dr = spanM / fromIntegral n
      fracs = [ (fromIntegral i + 0.5) / fromIntegral n | i <- [0 .. n - 1] ]
      areas = map (* dr) chords
      weights = map (/ max 1e-12 (sum areas)) areas
      bendStiffness = map (sparBendEISpanwise inv) fracs
      twistStiffness = map (sparTwistGJSpanwise inv) fracs
      (unitBend, unitSlope) = integrateFlapBeam weights bendStiffness dr
      unitTwist = if null (braceSpars inv)
                     then membraneTwistShape inv weights
                     else integrateTwist weights twistStiffness dr
      bendCompliance = max 1e-12 (last unitBend)
      twistCompliance = max 1e-12 (last unitTwist)
      bendShape = map (/ bendCompliance) unitBend
      slopeShape = map (/ bendCompliance) unitSlope
      twistShape = map (/ twistCompliance) unitTwist
      dotList a b = sum (zipWith (*) a b)
      bendK = dotList weights bendShape / bendCompliance
      twistK = dotList weights twistShape / twistCompliance
      masses = map (* refMass) weights
      airMasses = map (\c -> rho * pi * c * c * dr / 4) chords
      totalMasses = zipWith (+) masses airMasses
      bendMass = dotList totalMasses (map (\x -> x * x) bendShape)
      crossMass = sum (zipWith4 (\m c b t -> -m * c * b * t / 2) totalMasses chords bendShape twistShape)
      pitchInertias = zipWith3 (\m a c -> m * c * c / 3 + a * c * c / 4 + rho * pi * c ** 4 * dr / 128)
        masses airMasses chords
      twistMass = dotList pitchInertias (map (\x -> x * x) twistShape)
      cb = 2 * siDampingRatio inv * sqrt (bendMass * bendK)
      ct = 2 * siDampingRatio inv * sqrt (twistMass * twistK)
      -- Free-trailing-edge flap-twist lag: a wing with NO chordwise/diagonal
      -- braces (pterosaur/arthurdactylus) leaves its hind edge free, so the
      -- membrane trailing edge LAGS the leading edge during the flap stroke -
      -- the flap rate drives spanwise twist (downstroke -> wash-in, upstroke ->
      -- wash-out). A braced wing (kestrel) has its TE restrained by the
      -- chordwise spar, so this coupling is suppressed. Gain is a lag [s]; 0
      -- disables it.
      flapTwistGain = if null (braceSpars inv) then 0.02 else 0.0
      -- Per-model twist cap. A braced wing (kestrel, raven, dune …) has its
      -- trailing edge restrained by the chordwise/diagonal spar, so it twists
      -- only a few degrees and its hardening wall sits low (90° cap, 1/8 soft
      -- range) — the original global behaviour. An unbraced single-finger wing
      -- (arthurdactylus) has nothing resisting torsion, so it is allowed to
      -- twist to a large angle before a much further-out hardening wall engages.
      (twistLimitRad, twistSoftFrac) =
        if null (braceSpars inv) then (140 * pi / 180, 0.5) else (90 * pi / 180, 0.125)
  in WingElasticTable dr bendShape slopeShape twistShape weights bendK twistK
       bendMass twistMass crossMass cb ct flapTwistGain twistLimitRad twistSoftFrac

-- | Cantilever (clamped root) out-of-plane bending under a distributed load.
-- Given per-station vertical forces @fz@ (root → tip, [N]) and bending
-- stiffnesses @EI@, returns @(deflections, slopes)@ — both root-clamped, with
-- the tip free. A uniform upward load therefore bends the tip upward and the
-- slope increases monotonically toward the tip.
integrateFlapBeam :: [Double] -> [Double] -> Double -> ([Double], [Double])
integrateFlapBeam forces stiffnesses dr
  | length forces < 2 || length forces /= length stiffnesses =
      (replicate (length forces) 0, replicate (length forces) 0)
  | otherwise =
      let n = length forces
          -- Bending moment at station i = sum of all outboard forces times
          -- their lever arm about station i (station spacing dr).
          momentAt i = sum
            [ (forces !! j) * (fromIntegral (j - i) * dr)
            | j <- [i .. n - 1] ]
          curvatures =
            [ momentAt i / max 1.0e-12 (stiffnesses !! i) | i <- [0 .. n - 1] ]
          -- Integrate curvature → slope, then slope → deflection.
          slopes = scanl (\slope kappa -> slope + kappa * dr) 0 curvatures
          deflections = scanl (\w slope -> w + slope * dr) 0 (take n slopes)
      in (take n deflections, take n slopes)

-- | Cantilever torsion under distributed sectional pitching moments. Given
-- per-station torques (root → tip, [N·m]) and torsional stiffnesses @GJ@,
-- returns the twist per station [rad], root-clamped. A nose-down (negative)
-- outboard moment therefore washes the tip out (negative twist).
integrateTwist :: [Double] -> [Double] -> Double -> [Double]
integrateTwist torques stiffnesses dr
  | length torques < 2 || length torques /= length stiffnesses =
      replicate (length torques) 0
  | otherwise =
      let n = length torques
          torqueAt i = sum [ torques !! j | j <- [i .. n - 1] ]
          twistRates =
            [ torqueAt i / max 1.0e-12 (stiffnesses !! i) | i <- [0 .. n - 1] ]
          twists = scanl (\phi rate -> phi + rate * dr) 0 twistRates
      in take n twists

-- | Thomas algorithm for a tridiagonal system. @lower@/@diag@/@upper@/@rhs@
-- are length-@n@ arrays (the conventional layout: @lower !! 0@ and
-- @upper !! (n-1)@ are unused). Returns the solution, or @[]@ on a degenerate
-- pivot.
solveTridiagonal :: [Double] -> [Double] -> [Double] -> [Double] -> [Double]
solveTridiagonal lower diag upper rhs
  | null diag = []
  | otherwise = backSub (n - 1) 0 []
  where
    n = length diag
    (cpArr, dpArr) =
      let go i prevCp prevDp cps dps
            | i >= n = (reverse cps, reverse dps)
            | i == 0 =
                let denom = diag !! 0
                    cp0 = (upper !! 0) / denom
                    dp0 = (rhs !! 0) / denom
                in go 1 cp0 dp0 (cp0 : cps) (dp0 : dps)
            | otherwise =
                let denom = (diag !! i) - (lower !! i) * prevCp
                    cpI = (if i == n - 1 then 0 else upper !! i) / denom
                    dpI = ((rhs !! i) - (lower !! i) * prevDp) / denom
                in go (i + 1) cpI dpI (cpI : cps) (dpI : dps)
      in go 0 0 0 [] []
    backSub i xNext acc
      | i < 0 = acc
      | otherwise = backSub (i - 1) xI (xI : acc)
          where xI = (dpArr !! i) - (cpArr !! i) * xNext

-- | Tension-membrane twist mode shape for an UNBRACED wing (pterosaur /
-- arthurdactylus). A taut membrane couples every station to its neighbours by
-- spanwise tension, so the trailing-edge twist obeys a discrete Laplace
-- equation along the span -- each point pulls on the next -- instead of a
-- cantilever's one-way torque accumulation. Root is the body attachment
-- (theta_0 = 0); the tip is a free edge (theta_n = theta_{n-1}, no tension
-- force across it); local chordwise torsional stiffness (LE rod + membrane
-- baseline) grounds each station. A hinge deflection (leg reflex) therefore
-- DIFFUSES smoothly to the tip through the tension, rather than a fixed reflex
-- baked into the section. Returns the un-normalized twist field (tip = last).
membraneTwistShape :: SparInventory -> [Double] -> [Double]
membraneTwistShape inv weights =
  let n = length weights
      tension = siMembraneGJ inv   -- spanwise tension coupling (N*m^2)
      frac i = (fromIntegral i + 0.5) / fromIntegral n
      gj i = sparTwistGJSpanwise inv (frac i)
      -- Unknowns theta_1..theta_{n-1} (theta_0 = 0 fixed at the body).
      m = n - 1
      diag = [ 2 * tension + gj (j + 1) | j <- [0 .. m - 2] ]
             ++ [ tension + gj m ]
      lower = 0 : replicate (m - 1) (-tension)
      upper = replicate (m - 1) (-tension) ++ [0]
      rhs = [ weights !! (j + 1) | j <- [0 .. m - 1] ]
      thetaTail = solveTridiagonal lower diag upper rhs
  in 0 : thetaTail

-- | First-order relaxation of a deflection toward a target (unconditionally
-- stable: for @dt <= 0@ holds, for @tau <= 0@ snaps to target).
relaxDeflection :: Double -> Double -> Double -> Double -> Double
relaxDeflection dt tau current target
  | dt <= 0 = current
  | tau <= 0 = target
  | otherwise = current + (target - current) * (1 - exp (-dt / tau))

-- | Soft asymptotic saturation, replacing the hard deflection clamp. A hard
-- clamp flattens every outboard station whose target exceeds the limit into a
-- plateau with a slope discontinuity -- the visible "fold" in the spar line.
-- tanh approaches the limit smoothly, so the spar only ever curves, never kinks,
-- no matter how large the load.
softSaturate :: Double -> Double -> Double
softSaturate limit x = limit * tanh (x / max 1.0e-9 limit)