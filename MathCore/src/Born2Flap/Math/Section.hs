{-# LANGUAGE DerivingStrategies #-}
{-# LANGUAGE StrictData #-}

-- | Passive-adaptive airfoil sections — the material/design properties that turn
-- a rigid outline into an aeroelastic wing, plus the thin-airfoil response they
-- produce.
--
-- A @SectionProfile@ is attached to every spanwise station of the planform (and,
-- later, to every patch of the strip × patch mesh). It expresses exactly the two
-- behaviours the owner asked for:
--
--   * __membrane cupping__ — regions with a nonzero @spMembraneK@ deepen their
--     camber under load, but this is NOT a free elastic billow: the depth is
--     bounded by @spCamberCap@, the finite bend of the chordwise spar (the
--     section-stiffening rod) plus the tensioned membrane. A braced inboard
--     section has a small cap (it stays open/flat); the unbraced outboard hand
--     wing has a larger cap (it cups deeper under the same load). @spMembraneTau@
--     is how fast it settles.
--
--   * __inbuilt reflex__ — regions with @spReflex@ carry a trailing-edge reflex
--     that trims the nose-down pitching moment of their camber toward neutral
--     (0 = conventional cambered section, 1 = flying-wing neutral). This is what
--     couples the wing to the tail: a more reflexed wing needs less tail
--     downforce to hold trim.
--
-- All quantities are dimensionless except @spMembraneTau@ [s]. Camber is carried
-- as a fraction of chord @f/c@ (positive = cambered up). The thin-airfoil
-- approximations below are the robust defaults; they are the tuning surface for
-- later calibration, not hand-fitted magic.
module Born2Flap.Math.Section
  ( SectionProfile(..)
  , defaultBirdArmSection
  , defaultBirdHandSection
    -- * Thin-airfoil response (camber + reflex)
  , zeroLiftAngle
  , sectionPitchMomentCoeff
  , sectionTwistLever
  , sectionTwistMomentCoeff
    -- * Aeroelastic membrane dynamics
  , membraneCamberTarget
  , relaxCamber
  ) where

-- | Per-station material/design properties of one airfoil section.
data SectionProfile = SectionProfile
  { spRestCamber  :: !Double  -- ^ built-in camber @f/c@ (0 = flat, + = cambered up)
  , spReflex      :: !Double  -- ^ reflex 0..1 (0 = none, 1 = neutral pitching moment)
  , spMembraneK   :: !Double  -- ^ cupping compliance: extra camber per unit Cn (slope at zero load)
  , spCamberCap   :: !Double  -- ^ max load-induced cupping depth @f/c@ — the finite bend of the chordwise spar, NOT a free membrane
  , spMembraneTau :: !Double  -- ^ membrane relaxation time constant [s]
  } deriving stock (Eq, Show)

-- The attached-flow camber feedback is approximately 2*(dCl/dα)*spMembraneK.
-- Keep this below unity for a stable static equilibrium (relaxation alone
-- cannot cure divergence): with spMembraneK ≤ 0.03 and lift slopes ~4-5 the
-- gain stays ~0.25. The cupping saturates at spCamberCap — the chordwise spar
-- can only bend so far, so camber never diverges; this replaces the old
-- unbounded linear billow with a physically bounded spar bend.
-- | Bird armwing (inboard): higher built-in camber (thick cambered arm), mild
-- reflex, and a SMALL cupping cap — the chordwise "mid-chord" + diagonal braces
-- hold the section open and flat, so it cups only a little under load.
defaultBirdArmSection :: SectionProfile
defaultBirdArmSection = SectionProfile
  { spRestCamber = 0.030
  , spReflex = 0.05
  , spMembraneK = 0.020
  , spCamberCap = 0.010
  , spMembraneTau = 0.055
  }

-- | Bird handwing (outboard): lower built-in camber (thin, flatter primaries),
-- more reflex (washed-out tip feathers that resist the nose-down moment), and a
-- LARGER cupping cap — the chordwise braces end here, so the unbraced section
-- cups deeper under the same load; the deeper flapping airfoil comes from this
-- (driven by wing twist), not from a free elastic membrane.
defaultBirdHandSection :: SectionProfile
defaultBirdHandSection = SectionProfile
  { spRestCamber = 0.016
  , spReflex = 0.15
  , spMembraneK = 0.045
  , spCamberCap = 0.050
  , spMembraneTau = 0.040
  }

-- | Zero-lift angle shift from camber [rad]. Thin-airfoil theory: a cambered
-- mean line with max camber @f/c@ has @alpha₀ ≈ -2·(f/c)@ — positive camber
-- produces lift at zero incidence. This is the @camber → lift@ coupling.
zeroLiftAngle :: Double -> Double
zeroLiftAngle camber = -2.0 * camber

-- | Section pitching-moment coefficient about the quarter-chord [dimensionless],
-- from camber and reflex. Conventional camber is nose-down (negative); reflex
-- (0..1) trims that toward neutral. For the rendered parabolic mean line
-- z/c = 4*m*x*(1-x), thin-airfoil Fourier coefficients are A1=4*m, A2=0,
-- hence Cm(c/4)=pi/4*(A2-A1)=-pi*m. This is consistent with alpha0=-2*m.
sectionPitchMomentCoeff :: Double -> Double -> Double
sectionPitchMomentCoeff camber reflex =
  let momentK = pi
      -- Reflex 0..1 trims the camber nose-down moment toward neutral (reflex = 1
      -- -> Cm = 0). Past neutral (reflex > 1) the reflexed trailing edge is a
      -- tail-like upward-deflected flap: its nose-up Cm scales with the excess
      -- reflex deflection and is INDEPENDENT of camber. This is why a flat but
      -- strongly reflexed root still produces real aerodynamic downforce (a tail
      -- moment) instead of vanishing when camber ~ 0 near the shoulder.
      trim = max 0 reflex
      camberTerm = -momentK * camber * (1.0 - min 1.0 trim)
      reflexTerm = 0.3 * max 0 (trim - 1.0)
  in camberTerm + reflexTerm

-- | Chordwise offset of the aerodynamic centre from the *effective* torsional
-- axis, as a fraction of chord, at a given span fraction. Thin-airfoil AC sits
-- at @0.25c@, but the elastic axis is NOT at the leading edge everywhere: the
-- braced inboard arm wing (diagonal LE→TE brace + mid-chord spar) holds its
-- torsional centre AFT (≈0.15c), leaving only ~0.05c for the lift to twist it;
-- the unbraced outboard hand wing has its elastic axis at the leading edge, so
-- a reduced ~0.10c AC offset twists it. This concentrates aeroelastic washout in
-- the hand wing (the part a real bird twists) and keeps the stiff, braced arm
-- wing from washing out under the accumulated outboard torque — the inner wing
-- stays near its geometric incidence while the tip washes out with load. Using a
-- single full-LE lever (0.25c) everywhere had eaten the lift-curve slope and made
-- the elevator feel weak under load; the spanwise split keeps that authority.
sectionTwistLever :: Double -> Double
sectionTwistLever frac =
  let f = clamp01 frac
      t = clamp01 ((f - 0.15) / 0.45)
      s = t * t * (3.0 - 2.0 * t)   -- smoothstep inboard → outboard
  in 0.02 + 0.028 * s

-- | Section pitching-moment coefficient about the LEADING-EDGE elastic axis
-- (the twist axis), not the quarter-chord AC. It is the camber/reflex AC moment
-- plus the lift acting at the @lever@ offset. The lift term is load-proportional:
-- positive @cl@ deepens the nose-down washout (delaying tip stall), negative @cl@
-- (upstroke / reversed flow) reverses it into nose-up wash-in — the hand-wing
-- reversal a real bird shows on the upstroke.
sectionTwistMomentCoeff :: Double -> Double -> Double -> Double -> Double
sectionTwistMomentCoeff camber reflex lever cl =
  sectionPitchMomentCoeff camber reflex - lever * cl

-- | Membrane cupping target camber @f/c@ under a local normal-force coefficient
-- @cn@. A positive @cn@ (lift up, suction on top) cups the section deeper (more
-- positive camber); a negative @cn@ reverses the cup.
--
-- The cupping is NOT a free elastic billow: it saturates at @spCamberCap@, the
-- finite bend of the chordwise spar (plus tensioned membrane) that holds the
-- section. Near zero load the response is the linear slope @spMembraneK@; as the
-- spar bends toward its limit the response flattens (tanh). A braced inboard
-- section has a small cap and cups little; the unbraced outboard hand wing has a
-- larger cap and cups deeper — the deeper flapping airfoil forms outboard where
-- wing twist raises the local load, exactly where the chordwise spar is absent.
membraneCamberTarget :: SectionProfile -> Double -> Double
membraneCamberTarget profile cn =
  let cap = max 1e-6 (spCamberCap profile)
  in spRestCamber profile + cap * tanh (spMembraneK profile * cn / cap)

-- | First-order relaxation of camber toward a target (unconditionally stable).
relaxCamber :: Double -> Double -> Double -> Double -> Double
relaxCamber dt tau current target
  | dt <= 0 = current
  | tau <= 0 = target
  | otherwise = current + (target - current) * (1 - exp (-dt / tau))

clamp01 :: Double -> Double
clamp01 value = max 0.0 (min 1.0 value)