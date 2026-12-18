{-# LANGUAGE DerivingStrategies #-}
{-# LANGUAGE StrictData #-}

-- | A "model config": the complete physical definition of one bird — its wing
-- outline plus the carbon-rod spar inventory that bends and twists that outline
-- under load, and its dry mass. Nothing model-specific lives in the solver:
-- every aerodynamic and aeroelastic number is DERIVED from the 'WingShape',
-- 'SparInventory' and mass carried here, so a second model (different rods,
-- different wing shape, different weight) is a new 'WingModel' value, not a new
-- code path and not a magic constant.
--
-- Spars are an OPEN-ENDED LIST (see 'Spar'): each bird carries its own spars
-- with individual diameter (thickness) and length, so a raven and a kestrel no
-- longer share a single scaled copy — they each own their rods. Add a spar by
-- adding a list entry; add a bird by writing a new 'WingModel'.
module Born2Flap.Math.Model
  ( WingModel(..)
  , kestrelModel
  , kestrelGeometryScale
  , ravenModel
  , prototypeModel
  , turtleModel
  , kestrelLightModel
  , aetherMantaModel
  , duneModel
  , duneBackModel
  , duneFrontWing
  , duneBackWing
  , arthurModel
  , withWingCamberBias
  , mkWingModel
  , mkWingModelN
  ) where

import Born2Flap.Math.Planform
  ( WingShape(..), ShapeStation(..), SpanStation(..), defaultBirdWing, scaleWing
  , shapeTwistRad, shapeSection, shapeStructure, shapeStationsAt
  , stripCount, airDensity, addedAirGain, referenceWingMassKg, shapeFlapInertia )
import Born2Flap.Math.Section (SectionProfile(..))
import Born2Flap.Math.Structure
  ( Spar(..), SparKind(..), SparInventory(..), kestrelSpars
  , WingElasticTable, mkWingElasticTable )

data WingModel = WingModel
  { wmName     :: !String            -- ^ human-readable model identifier
  , wmWing     :: !WingShape         -- ^ outline: span, shoulder, stations (with per-station section/structure)
  , wmSpars    :: !SparInventory     -- ^ carbon-rod inventory driving spanwise EI/GJ
  , wmMassKg   :: !Double            -- ^ dry mass of the whole bird [kg] (Chaos body mass + airframe inertia)
  , wmStations :: ![SpanStation]     -- ^ resampled solver stations at strip midpoints
  , wmElastic  :: !WingElasticTable  -- ^ precomputed beam/twist modes, masses, stiffness
  , wmFlapInertiaWet :: !Double      -- ^ flap-hinge inertia incl. entrained air [kg·m²]
  , wmFlapInertiaDry :: !Double      -- ^ flap-hinge inertia, structure only [kg·m²]
  } deriving stock (Eq, Show)

-- | Build a 'WingModel' and precompute its rate-independent solver tables
-- (strip geometry + wing elasticity). The per-step solver reads ONLY these
-- tables: recomputing the planform interpolation and beam integration per
-- physics step (the old path re-sorted the outline per strip per trial
-- velocity) was the dominant frame cost.
mkWingModelN :: Int -> String -> WingShape -> SparInventory -> Double -> WingModel
mkWingModelN n name wing spars mass =
  let stations = shapeStationsAt wing n
      chords = map spanChord stations
      elastic = mkWingElasticTable spars referenceWingMassKg airDensity
        chords (wsSpanM wing) n
      flapWet = shapeFlapInertia referenceWingMassKg (airDensity * addedAirGain) wing
      flapDry = shapeFlapInertia referenceWingMassKg 0 wing
  in WingModel name wing spars mass stations elastic flapWet flapDry

mkWingModel :: String -> WingShape -> SparInventory -> Double -> WingModel
mkWingModel = mkWingModelN stripCount

-- | Small built-in airfoil camber adjustment, expressed as a fraction of
-- chord. This changes the same section camber used for zero-lift angle,
-- quarter-chord pitching moment, membrane shape and rendered geometry.
-- Preserve the attached root and blend into the free membrane over 16% span.
withWingCamberBias :: Double -> WingModel -> WingModel
withWingCamberBias requested model =
  mkWingModelN (length (wmStations model)) (wmName model) (wing {wsStations=map adjust (wsStations wing)}) (wmSpars model) (wmMassKg model)
  where
    wing=wmWing model
    bias=max (-0.01) (min 0.01 requested)
    adjust station =
      let t=max 0 (min 1 (ssFraction station/0.16))
          freedom=t*t*(3-2*t)
          profile=ssSection station
      in station {ssSection=profile {spRestCamber=spRestCamber profile+freedom*bias}}

-- | The reference kestrel: 0.55 m half-span (1.10 m full span), 50 g dry mass,
-- 2.0 mm inner → 1.6 mm outer LE mainspar + diagonal/mid-chord brace box.
-- PTK 7465 (or 7465 Plus) servo.
kestrelModel :: WingModel
kestrelModel = mkWingModel "kestrel" kestrelMembraneWing flightSpars 0.050
  where
    -- Effective skin/brace calibration (not measured carbon material values).
    -- Increase load-dependent bending without lengthening the carbon rods.
    -- User-requested torsional spring (recoil) scale 16.8: 4x stiffer than
    -- the old 4.2. Stiffening holds the downstroke airfoil posture under
    -- load (pronation -2.3deg vs -6.3deg at cruise): downstroke thrust ~+60%,
    -- small-wing drag brake removed in differential-amplitude flapping.
    -- Upper sweet-spot bound per TwistBoostAudit; beyond ~25 the elastic
    -- twist (and thus the visible recoil) vanishes.
    -- Bending: 3.6 -> 4.8 (+33% EI). The old 3.6 let the spars flex too much;
    -- 4.8 is the stiffness scale only — the rods and geometry are unchanged.
    -- Twist: 16.8 -> 8.4 -> 6.8 -> 5.44. The 4x spring was the right thrust
    -- lever, but it suppressed the elastic washout to ~2 deg tip (6 m/s audit)
    -- — the wing read as stiff in flight and on screen. 8.4 (2x the original
    -- 4.2) restored ~3.8 deg of live washout; the stiffer carbon recoil spring
    -- (glassfibre -> carbon) firmed the wings further, so twist is relaxed in
    -- stages (6.8, then a further 20% to 5.44) for more elastic washout.
    -- Bend 5.4 -> 4.8 is the stiffness scale only — the rods and geometry are
    -- unchanged. Bend is intentionally stiffened 10% (4.8 -> 5.28) so the wing
    -- flexes LESS, while twist gets MORE elastic washout.
    -- Keep the main spar's arc restrained while letting the membrane rotate
    -- around it: +25% bending stiffness, -20% torsional stiffness. These are
    -- independent material gains; forces and inertia receive no extra boost.
    -- flightSpars is the single canonical inventory: every kestrel-family bird
    -- (kestrel, raven, prototype, kestrel-light, turtle, articulated, gearbox,
    -- pterosaur) derives from kestrelSpars, which now carries the ONE global
    -- carbon calibration (siBendScale / siTwistScale) plus the correct physical
    -- rod diameters in kestrelSparList. No per-model bend/twist override.
    flightSpars = kestrelSpars

-- Matches the current native KestrelMeshScale and KestrelScale. Shoulder
-- placement is (3, +/-1, 2) cm; it is not scaled by the renderer.
-- The attached root defines zero incidence. Preserve relative washout from
-- the template, not its old +6.5 degree root mounting offset: the actual
-- mounting incidence is supplied separately by VerticalMountAngle.
kestrelGeometryScale :: Double
kestrelGeometryScale = 0.55

kestrelMembraneWing :: WingShape
kestrelMembraneWing = defaultBirdWing
  { wsSpanM=kestrelGeometryScale, wsShoulderM=0.01, wsRootHeightM=0.02,
    wsStations=zipWith at [0..] outline }
  where
    outline = [(8.9537,-32.0000),(1.8829,-35.2478),(0.4742,-34.5084),
      (0.2523,-33.7690),(0.0303,-33.0296),(-0.1917,-32.2902),
      (-0.8824,-30.8563),(-1.7554,-29.4212),(-2.6284,-27.9861),
      (-3.5014,-25.0872),(-4.3744,-20.0466),(-5.2475,-14.3027),
      (-6.1205,-6.1205)]
    at i (le,te) =
      let f=fromIntegral (i::Int)/12
          profile=shapeSection defaultBirdWing f
          attachment=min 1 (f/0.16)
          freedom=attachment*attachment*(3-2*attachment)
          scaleCm=kestrelGeometryScale/100
          reflexBlend=max 0 (1-f/0.40)   -- base reflex, fading over the arm wing
      in ShapeStation f (-(0.03+le*scaleCm)) ((le-te)*scaleCm)
           ((shapeTwistRad defaultBirdWing f-shapeTwistRad defaultBirdWing 0)*180/pi) 0
           -- Owner: a few degrees of trailing-edge-up reflex concentrated at the
           -- base (arm wing) trims the inboard nose-down moment; it fades to zero
           -- by ~40% span so the outboard hand wing keeps its free washout.
           (profile {spReflex=0.30*reflexBlend,spRestCamber=freedom*spRestCamber profile,
                     spMembraneK=freedom*spMembraneK profile,
                     spCamberCap=freedom*spCamberCap profile})
           (shapeStructure defaultBirdWing f)

-- | RavenCrow ornithopter construction mount angles (fixed; no hidden servo).
-- The flap-hinge axis is mounted at (horizontal servo mount, vertical servo
-- mount); the wing is then fixed to the servo arm at (horizontal wing mount,
-- vertical wing mount) deviation around the arm screw. The kestrel (and every
-- other model sharing 'defaultBirdWing') keeps all four at zero = parallel,
-- pure-dihedral flapping.

-- | Horizontal SERVO mount angle [deg]: yaws the flap-hinge axis back in the
-- horizontal plane (back-sweep positive). Each stroke then sweeps the wing
-- fore/aft, so section angle of attack varies with up/down position -- a
-- position-dependent "drag rudder". Max ~30 deg.
ravenServoMountAngleDeg :: Double
ravenServoMountAngleDeg = 20

-- | Vertical SERVO mount angle [deg]: pitches the flap-hinge axis (nose-up
-- positive). Shifts the stroke plane and biases the neutral incidence.
ravenServoPitchDeg :: Double
ravenServoPitchDeg = -12

-- | Horizontal WING mount angle [deg]: fixes the wing yawed relative to the
-- servo arm around the arm screw (back-sweep positive). Adds to the servo
-- mount, so total neutral sweep = servo + wing = 45 deg.
ravenServoArmAngleDeg :: Double
ravenServoArmAngleDeg = 25

-- | Vertical WING mount angle [deg]: fixes the wing pitched relative to the
-- servo arm (nose-up positive). Total neutral incidence = servo pitch + wing
-- pitch = -12 + 10 = -2 deg.
ravenWingPitchDeg :: Double
ravenWingPitchDeg = 10

-- | RavenCrow (nature valley): 0.66 m half-span (1.32 m full span), the kestrel
-- outline scaled 1.2x. Its spars are its OWN list (the kestrel construction at
-- 1.2x, written out with specific diameters/lengths so any rod can be edited
-- independently). Mass scales ~s^3 (structural similarity): 50 g x 1.2^3.
ravenModel :: WingModel
ravenModel = mkWingModel "raven" ravenWing ravenSpars 0.086
  where
    ravenWing = (scaleWing 1.2 defaultBirdWing)
      { wsMountAngleDeg = ravenServoMountAngleDeg
      , wsServoPitchDeg = ravenServoPitchDeg
      , wsArmAngleDeg = ravenServoArmAngleDeg
      , wsWingPitchDeg = ravenWingPitchDeg
      }

-- | Prototype (training arena): 0.495 m half-span (0.99 m full span), the
-- kestrel outline scaled 0.9×, with its own 0.9× spar list. Mass 50 g × 0.9³.
prototypeModel :: WingModel
prototypeModel = mkWingModel "prototype" (scaleWing 0.9 defaultBirdWing) prototypeSpars 0.036

-- | Neon turtle (void level): reuses the kestrel outline; the void disables
-- gravity and uses dense-medium drag, so its mass is only a placeholder.
turtleModel :: WingModel
turtleModel = mkWingModel "turtle" defaultBirdWing kestrelSpars 0.050

-- | Light kestrel sub-variant: the SAME outline as the reference kestrel but
-- half the dry mass (25 g) and every carbon rod thinned by @0.5^(1/4) ≈ 0.841@.
-- Because bending/torsional stiffness scales as the rod diameter to the 4th
-- power (EI, GJ ∝ d⁴), thinning the rods by 0.841 exactly halves the stiffness,
-- which cancels the half weight — so this wing flexes to the SAME ideal airfoil
-- as the 50 g kestrel. It pairs with a weaker, faster servo (Blue Arrow AF
-- D43S-6.0-MG), whose higher no-load speed earns a faster flap at the lighter
-- bird's natural cadence.
kestrelLightModel :: WingModel
kestrelLightModel = mkWingModel "kestrel-light" kestrelMembraneWing kestrelLightSpars 0.025

-- | AetherManta — the user's own production ornithopter (29 g, Blue Arrow AF
-- D43S-6.0-MG micro servo). The flap-hinge axis is mounted at a 13° horizontal
-- angle ('wsMountAngleDeg'), so each stroke sweeps the fin fore/aft in the
-- horizontal plane instead of pure vertical dihedral — the manta's signature
-- thrust signature. The fin is its OWN broad low-aspect-ratio membrane outline
-- (extracted from Tools/_aether-manta.svg "wing membrane"), not a scaled
-- kestrel. Its spars are the EXACT ones drawn in the SVG (same layer names,
-- same stroke-width = rod diameter, same lengths), scaled only by the fin span.
-- The wing membrane is Orcon closed-cell foam, 0.2 mm (see foam constants).
aetherMantaMountAngleDeg :: Double
aetherMantaMountAngleDeg = 13.0

-- | AetherManta fin half-span [m]. The SVG fin spans 371.73 units root→tip; its
-- mean chord is ~1.33× the kestrel outline's, so the span is set to 0.477 m to
-- keep the single-wing area (and thus the D43S micro servo's force budget)
-- equal to the kestrel's proven reference. This same scale makes the SVG's
-- 239-unit outer mainspar land at 307 mm — nearly the kestrel's own 310 mm rod —
-- confirming the fin is kestrel-sized despite its broad, stubby planform.
mantaGeometryScale :: Double
mantaGeometryScale = 0.477

-- | SVG-units → metres for the fin: span (371.73 u) maps to 0.477 m. Every spar
-- length and lever below is its drawn SVG length times this factor.
mantaUnitM :: Double
mantaUnitM = mantaGeometryScale / 371.73

-- | AetherManta spar inventory — the EXACT spars of the SVG "right side" layer.
-- Rod diameters are the SVG stroke-widths verbatim (inner main Ø2.0, outer main
-- Ø1.2, diagonal Ø0.8, wing base Ø0.7). The "frame spar" (Ø1.2, the root-chord
-- rib) and "beak" (Ø1.0) are fuselage structure, not spanwise wing spars, so
-- they live with the body, not this list. Orcon foam (vs the kestrel's film):
-- a stiffer, more damped membrane — double the baseline torsional stiffness
-- (holds surface tension) and 2.5× the modal damping ratio (less flutter).
mantaSpars :: SparInventory
mantaSpars = kestrelSpars
  { siBendScale    = 0.8     -- REAL fin whips hard: thin carbon rods + the 13°
                             -- flap-hinge mount mean the outboard membrane bends
                             -- several cm under flap loads (owner flies it on
                             -- Blue Arrow D43S micro servos, it flexes a lot)
  , siTwistScale   = 0.8     -- owner: MUCH more twist (fin read as bending "parallel")
                             -- The diagonal + wing-base braces stop at 20%/12.5%
                             -- span, so the mid/outboard fin carries only
                             -- membrane GJ + main-spar torsion and washes out
                             -- freely under the nose-down pitching moment; the
                             -- NEW root reflex spar holds the root in reflex
                             -- while the outboard stays soft (see mantaSparList)
  , siMembraneGJ   = 2.0e-2  -- foam holds surface tension ~2× the film baseline
  , siDampingRatio = 0.05    -- closed-cell foam: damped recoil, flutter-resistant
  , siSpars        = mantaSparList
  }

mantaSparList :: [Spar]
mantaSparList =
  [ Spar "inner mainspar" SparMain  2.0e-3 (164.11*mantaUnitM) 0.0 0.0 0.4267
  , Spar "outer mainspar" SparMain  1.2e-3 (239.12*mantaUnitM) 0.0 0.3903 1.0
  , Spar "diagonal spar"  SparBrace 0.8e-3 (119.96*mantaUnitM) (92.35*mantaUnitM) 0.0 0.1956
  , Spar "wing base spar" SparBrace 0.7e-3 (128.53*mantaUnitM) (118.93*mantaUnitM) 0.0 0.1253
  -- Owner-added root-chord reflex spar: a chordwise rib at the base, running
  -- from the diagonal spar's leading-edge root aft across the full root chord
  -- (~0.225 m). It sets a few degrees of trailing-edge-up reflex into the root
  -- section — the flying-wing stability trim — and torsionally locks the root
  -- so only the outboard fin washes out. Ø0.7 matches the wing base spar; span
  -- extent is the immediate root region only.
  , Spar "root reflex spar" SparBrace 0.7e-3 (175.0*mantaUnitM) (175.0*mantaUnitM) 0.0 0.08
  ]

-- | Orcon closed-cell foam (0.2 mm) membrane — material correction vs the
-- kestrel's thin film. Foam is stiffer in-plane, so it billows LESS under load
-- (lower membrane compliance = fewer, shallower cups), but it damps the cup
-- more slowly (longer relaxation) and resists flutter: a touch "tougher",
-- holds surface tension better, oscillates more damped. These are provisional
-- material calibrations (no measured constants yet), chosen from the physical
-- reasoning above rather than hand-tuned.
orconMembraneKScale :: Double
orconMembraneKScale = 0.67

orconMembraneTauScale :: Double
orconMembraneTauScale = 2.0

-- | AetherManta pectoral fin — its OWN broad low-aspect-ratio membrane outline,
-- extracted from Tools/_aether-manta.svg "wing membrane" (path7), re-expressed
-- in the same (span, chord) convention as 'kestrelMembraneWing' (span=100
-- units, LE forward/positive, TE aft/negative). The chord peaks just outboard
-- of the root (≈50 units) and stays broad to ~60% span before rounding to the
-- tip — the manta's stubby fin, not the kestrel's steady taper.
mantaMembraneWing :: WingShape
mantaMembraneWing = defaultBirdWing
  { wsSpanM = mantaGeometryScale
  , wsShoulderM = 0.08   -- fins hinge at the disc's ±8 cm shoulder (RavenCrow Design 6)
  , wsRootHeightM = 0.0
  , wsStations = zipWith at [0..] outline }
  where
    outline = [(22.5874,-24.6188),(22.2105,-27.1451),(21.7725,-28.1795),
      (21.2628,-27.8160),(20.6462,-26.6460),(19.8150,-25.2173),
      (18.1623,-23.6445),(15.9048,-21.7336),(13.3220,-19.4062),
      (10.4905,-16.5432),(7.4170,-12.9315),(4.0364,-8.1012),(-0.0000,0.0000)]
    at i (le,te) =
      let f = fromIntegral (i::Int)/12
          profile = shapeSection defaultBirdWing f
          attachment = min 1 (f/0.16)
          freedom = attachment*attachment*(3-2*attachment)
          scaleCm = mantaGeometryScale/100
      in ShapeStation f (-(0.02+le*scaleCm)) ((le-te)*scaleCm)
           (-3.0*f) 0   -- mild ~3° tip washout (broad fin needs less than a swept wing)
           -- Orcon foam membrane: stiffer (less billow) and more damped than the
           -- kestrel film. Reflex 0.30 = the owner-added root-chord spar's "few
           -- degrees of trailing-edge-up reflex": trims ~30% of the camber nose-
           -- down moment toward neutral (flying-wing stability) so the tail works
           -- less hard and pitch control reads more pronounced.
           (profile { spReflex=0.30, spRestCamber=freedom*spRestCamber profile,
                      spMembraneK=freedom*spMembraneK profile*orconMembraneKScale,
                      spCamberCap=freedom*spCamberCap profile*orconMembraneKScale,
                      spMembraneTau=spMembraneTau profile*orconMembraneTauScale })
           (shapeStructure defaultBirdWing f)

aetherMantaModel :: WingModel
aetherMantaModel = mkWingModel "aether-manta"
  (mantaMembraneWing { wsMountAngleDeg = aetherMantaMountAngleDeg })
  mantaSpars 0.029

-- | Rod-diameter scale that halves stiffness: EI, GJ ∝ d⁴ ⇒ half stiffness at
-- Ø × 0.5^(1/4).
kestrelLightRodScale :: Double
kestrelLightRodScale = (1/2) ** (1/4)

-- | The light kestrel's spar inventory: the kestrel construction with every rod
-- thinned by 'kestrelLightRodScale'. Lengths, lever arms, the tensioned-membrane
-- baseline and the shared bend/twist calibration gains are unchanged — the wing
-- is the same size, just lighter and softer in exact proportion to its weight.
kestrelLightSpars :: SparInventory
kestrelLightSpars = kestrelSpars
  { siSpars = map thin (siSpars kestrelSpars) }
  where
    thin s = s { spDiameter = spDiameter s * kestrelLightRodScale }

-- | The splice fraction where the inner main spar hands off to the outer main
-- spar. It is the ratio inner-length ∕ half-span; because uniform scaling
-- multiplies both, it is invariant across the kestrel / raven / prototype.
spliceFrac :: Double
spliceFrac = 222e-3 / 0.55  -- ≈ 0.4036

-- | Raven spar inventory: kestrel material + calibration, a 1.2×³ tensioned-
-- membrane baseline, and the raven's own explicit spar list.
ravenSpars :: SparInventory
ravenSpars = kestrelSpars
  { siMembraneGJ = siMembraneGJ kestrelSpars * 1.2 ^ 3
  , siSpars = ravenSparList
  }

-- | Prototype spar inventory: 0.9×³ membrane baseline + its own spar list.
prototypeSpars :: SparInventory
prototypeSpars = kestrelSpars
  { siMembraneGJ = siMembraneGJ kestrelSpars * 0.9 ^ 3
  , siSpars = prototypeSparList
  }

-- | Raven's individual spars (1.2× the kestrel construction).
ravenSparList :: [Spar]
ravenSparList =
  [ Spar "inner main" SparMain  2.40e-3 266.4e-3 0.0 0.0      spliceFrac
  , Spar "outer main" SparMain  1.92e-3 372.0e-3 0.0 spliceFrac 1.0
  , Spar "diagonal"   SparBrace 0.96e-3 255.6e-3 253.2e-3 0.0 spliceFrac
  , Spar "mid chord"  SparBrace 0.96e-3 212.4e-3 205.2e-3 0.0 spliceFrac
  ]

-- | Prototype's individual spars (0.9× the kestrel construction).
prototypeSparList :: [Spar]
prototypeSparList =
  [ Spar "inner main" SparMain  1.80e-3 199.8e-3 0.0 0.0      spliceFrac
  , Spar "outer main" SparMain  1.44e-3 279.0e-3 0.0 spliceFrac 1.0
  , Spar "diagonal"   SparBrace 0.72e-3 191.7e-3 189.9e-3 0.0 spliceFrac
  , Spar "mid chord"  SparBrace 0.72e-3 159.3e-3 153.9e-3 0.0 spliceFrac
  ]

-- ── Dune ornithopter (dragonfly) ──────────────────────────────────────────
-- Two wing PAIRS (four wings) and no tail: four mount points on a glider-like,
-- helicopter-dragonfly fuselage. Each pair carries its OWN horizontal + vertical
-- servo mount angles and its OWN horizontal + vertical wing mount angles (the
-- four 'wsMount*' degrees of freedom already in 'WingShape'), plus a fore/aft
-- position 'wsMountX'. The front and back pairs are the SAME long, narrow,
-- tapered high-aspect-ratio outline — the dragonfly's four near-identical
-- membranes — differing only in mount angles and position.

-- | The shared Dune membrane: long, narrow, tapered (root 70 mm → tip 20 mm over
-- a 0.48 m half-span). Aspect ratio ≈ 0.48² / 0.0189 ≈ 12.2, the dragonfly's long
-- straight glider wing (cf. the kestrel's broad 0.55 m × 0.28 m armwing).
duneWing :: WingShape
duneWing = defaultBirdWing
  { wsSpanM = 0.48
  , wsRootHeightM = 0.03
  , wsShoulderM = 0.015
  , wsStations = zipWith at [0 ..] outline }
  where
    outline = [ (0.000, 0.070)  -- root chord 70 mm, STRAIGHT leading edge (unswept)
              , (0.000, 0.052)  -- mid: chord narrows, LE straight
              , (0.000, 0.034)
              , (0.000, 0.020)  -- tapered tip: 20 mm chord, pointed
              ]
    at i (le, ch) =
      let f = fromIntegral (i :: Int) / 3
          profile = shapeSection defaultBirdWing f
          structure = shapeStructure defaultBirdWing f
      in ShapeStation f le ch (negate (2.0 * f)) 0 profile structure

-- | Front wing pair: mounted FORWARD (+x). The four mount angles are DECOUPLED:
-- the flap HINGE (wsMountAngleDeg yaw + wsServoPitchDeg pitch) stays near the
-- body-X roll axis with only a small tilt, the net WING SWEEP comes from
-- wsMountAngleDeg + wsArmAngleDeg, and the WING INCIDENCE comes from
-- wsServoPitchDeg + wsWingPitchDeg. Net sweep = +3° +1° = +4° (clean back-swept
-- X-wing); net incidence = +1° +0° = +1° (slight nose-up lift).
duneFrontWing :: WingShape
duneFrontWing = duneWing
  { wsMountX = 0.085
  , wsMountAngleDeg = 3    -- hinge yaw: small aft tilt of the flap plane
  , wsServoPitchDeg = 1    -- hinge pitch: small nose-up tilt of the flap plane
  , wsArmAngleDeg = 1      -- wing yaw on arm → sweep = +3° +1° = +4° back-swept
  , wsWingPitchDeg = 0     -- wing incidence = +1° +0° = +1° (nose-up)
  }

-- | Back wing pair: mounted AFT (-x). The flap plane tilts OPPOSITE (but only
-- slightly) to the front pair — the two pairs flap in slightly DIFFERENT,
-- non-parallel planes, giving the dragonfly its fore/hind control differential
-- — while the net sweep stays the SAME +4° back-swept so the four membranes
-- form a clean symmetric X-wing. Net incidence = -1° -2° = -3° (nose-down):
-- the hind pair acts as the "tail", trimmed a few degrees lower than the front
-- pair for pitch stability.
duneBackWing :: WingShape
duneBackWing = duneWing
  { wsMountX = -0.115
  , wsMountAngleDeg = -3   -- hinge yaw: small forward tilt (opposite the front)
  , wsServoPitchDeg = -1   -- hinge pitch: small nose-down tilt (opposite the front)
  , wsArmAngleDeg = 7      -- wing yaw on arm → sweep = -3° +7° = +4° back-swept
  , wsWingPitchDeg = -2    -- wing incidence = -1° -2° = -3° (nose-down "tail")
  }

-- | Dune spar inventory: the dragonfly's long membrane is far more elastic than
-- the kestrel's stressed-skin carbon wing — thinner main spars (EI ∝ d⁴), a
-- much softer bend/twist calibration and membrane-like modal damping, so the
-- long narrow wing flexes and washes out strongly under load. NOTE the
-- direction: siBendScale/siTwistScale MULTIPLY stiffness (Structure.hs), so
-- LOWER = softer — these sit FAR below the kestrel baseline (1.65 / 0.40).
duneSpars :: SparInventory
duneSpars = kestrelSpars
  { siBendScale    = 0.30  -- half-again softer bending (was 0.6): the membrane bows deeply
  , siTwistScale   = 0.15  -- half-again softer torsion (was 0.30): strong free washout
  , siDampingRatio = 0.05  -- raised slightly as the springs soften to stay flutter-resistant
  , siSpars        = duneSparList
  }

-- | Dune's individual spars on the 0.48 m half-span: thin leading-edge rods and
-- light chordwise braces keep the long wing genuinely elastic.
duneSparList :: [Spar]
duneSparList =
  let duneSplice = 185e-3 / 0.48  -- inner main spar hand-off fraction
  in [ Spar "inner main" SparMain  1.20e-3 185e-3 0.0 0.0      duneSplice
     , Spar "outer main" SparMain  0.95e-3 295e-3 0.0 duneSplice 1.0
     , Spar "diagonal"   SparBrace 0.55e-3 175e-3 170e-3 0.0 duneSplice
     , Spar "mid chord"  SparBrace 0.55e-3 145e-3 140e-3 0.0 duneSplice
     ]

-- | The canonical "dune" model the host selects: carries the FRONT pair outline
-- and the whole-bird mass; the firmware vehicle attaches 'duneBackModel' as the
-- second pair (see 'Born2Flap.Math.FFI' modelById / 'FwContext').
duneModel :: WingModel
duneModel = mkWingModel "dune" duneFrontWing duneSpars 0.100

-- | The BACK pair as its own model (also selectable standalone for testing the
-- counter-rotated tail-rotor pair in isolation).
duneBackModel :: WingModel
duneBackModel = mkWingModel "dune-back" duneBackWing duneSpars 0.050

-- ── Arthurdactylus (giant gearbox ornithopter) ─────────────────────────────
-- A 4.5 m full-span forward-swept gearbox ornithopter — the grand long-distance
-- soarer. Flown with the SAME solver as the 0.55 m kestrel: every aerodynamic
-- and aeroelastic number is derived from this outline and spar inventory (the
-- "tune on the small bird, fly the big bird" workflow), so no solver code path
-- changes — only geometry, rods and mass differ.
--
-- Wing: high aspect ratio (~10), forward-swept leading edge (~18 deg tip),
-- root chord 0.90 m tapering to a 0.14 m pointed tip over the 2.25 m half-span,
-- washout 4 deg -> -4 deg tip. The swept-forward LE keeps the tip flying later
-- than the root — a stable, efficient long-glide wing.
--
-- Main spar: SEVEN carbon rods spliced end-to-end along the span (root O9 mm
-- stepped down to tip O3 mm) — the "many rods joined together" construction.
-- Two chordwise braces lock the inboard section against twist. The actino
-- fibrils (loose at the base, spanwise anti-twist stiffeners) are OPTIONAL for
-- the first prototype: add them back as SparBrace entries starting at ~10% span
-- (spRootFrac 0.1) when longitudinal twist limits need tightening.

-- | The canonical "arthurdactylus" model the host selects (physics id 8).
arthurModel :: WingModel
arthurModel = mkWingModel "arthurdactylus" arthurWing arthurSpars 2.0

-- | Arthurdactylus wing: forward-swept high-aspect-ratio planform.
arthurWing :: WingShape
arthurWing = defaultBirdWing
  { wsSpanM = 2.25          -- 4.5 m full span
  , wsRootHeightM = 0.16    -- tall shoulder (giant bird)
  , wsShoulderM = 0.05      -- 5 cm shoulder offset
  , wsMountX = 0
  , wsMountAngleDeg = 0
  , wsServoPitchDeg = 0
  , wsArmAngleDeg = 0
  , wsWingPitchDeg = 0
  , wsStations = zipWith at [0 ..] outline
  }
  where
    -- (leading-edge x offset, chord). LE sweeps FORWARD (negative x) toward the
    -- tip, giving the forward-swept outline. The tip is CRESCENT (rounded,
    -- recurved) rather than a tapered point: the tip chord holds at 30 cm and
    -- the trailing edge sweeps forward more than the leading edge, so the wing
    -- ends in a curved crescent rather than a needle point (matches the SVG).
    outline = [ (0.000, 0.90)   -- root: 90 cm chord
              , (-0.35, 0.58)   -- 25% span
              , (-0.55, 0.42)   -- 50% span
              , (-0.68, 0.34)   -- 75% span
              , (-0.76, 0.30) ] -- tip: rounded 30 cm chord (crescent)
    at i (le, ch) =
      let f = fromIntegral (i :: Int) / 4
          profile0 = shapeSection defaultBirdWing f
          structure = shapeStructure defaultBirdWing f
          -- Attachment ramp: the inboard ~16% of half-span is the reinforced
          -- shoulder/leg root, so its membrane cupping is limited (the legs and
          -- body hold it open); the outboard wing cups freely.
          attachment = min 1 (f / 0.16)
          freedom = attachment * attachment * (3 - 2 * attachment)
          -- Forward sweep needs a STRONG inboard reflex that forms a TAIL: the
          -- reflexed trailing edge of the inboard wing is the tailless pterosaur's
          -- stabiliser. The wing is attached at the WAIST, so the reflex runs
          -- full-neutral over the root->waist region and ENDS in a break at the
          -- waist (~40% span); outboard the hind edge is held only at the
          -- knee/ankle and twists freely.
          reflexBlend = max 0 (1 - f / 0.40)
          profile = profile0
            { spReflex = max (spReflex profile0) (2.0 * reflexBlend)
            , spRestCamber = freedom * spRestCamber profile0
            , spMembraneK = freedom * spMembraneK profile0
            , spCamberCap = freedom * spCamberCap profile0 }
      in ShapeStation f le ch (6.0 - 14.0 * f) 0 profile structure

-- | Arthurdactylus spar inventory (very soft, membrane-like giant wing).
arthurSpars :: SparInventory
arthurSpars = kestrelSpars
  { siBendScale = 0.009   -- bend more: deep membrane flex during the power stroke
  , siTwistScale = 0.00008 -- twist MUCH more: near-free spanwise torsion (further softened)
  , siMembraneGJ = 4e-6   -- membrane torsion essentially free (further softened)
  , siDampingRatio = 0.07 -- membrane damping: damp the free-TE twist limit cycle (anti-bounce)
  , siSpars = arthurSparList
  }

-- | Seven spliced LEADING-EDGE main-spar segments (root -> tip, O3 mm ->
-- O1.5 mm). The wing has NO chordwise braces (unlike a bird wing), so the
-- leading edge stays strong in bending while the section is free to twist:
-- torsion is resisted only by the membrane + the thin LE rod's own GJ, which
-- is exactly the "soft wing that twists hard" behaviour the forward-swept
-- membrane needs.
arthurSparList :: [Spar]
arthurSparList =
  let n = 7
      half = 2.25
      segFrac = 1.0 / fromIntegral n
      segLen = half * segFrac
      diam i = 3e-3 - 1.5e-3 * (fromIntegral i / fromIntegral (n - 1))
      mkMain i = Spar ("main spar " ++ show (i + 1)) SparMain (diam i) segLen
                   0.0 (fromIntegral i * segFrac) (fromIntegral (i + 1) * segFrac)
  in [ mkMain i | i <- [0 .. n - 1] ]