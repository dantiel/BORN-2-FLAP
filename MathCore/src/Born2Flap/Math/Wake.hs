-- Reduced-order unsteady near wake. Changes in bound circulation shed a
-- finite-core vortex loop at the trailing edge. These loops live in the AIR
-- frame and survive stroke reversal; they do not follow the wing or reset at
-- a phase boundary. The steady trailing wake remains in the finite-wing
-- polar/induced drag, so constant circulation does not emit a second wake.
module Born2Flap.Math.Wake
  ( Wake(..), Vortex(..), WakeSection(..), emptyWake, wakeVelocity
  , advanceWake, rotateWake, vortexVelocity, farFieldCutoff ) where

import Born2Flap.Math.Types (Vec3(..))
import qualified Born2Flap.Math.WingGeometry as G
import Born2Flap.Math.LiftField (transportVector)

data Vortex = Vortex
  { vortexCorners :: ![Vec3], vortexGamma :: !Double
  , vortexCore :: !Double, vortexAge :: !Double
  , vortexSide :: !Int              -- ^ -1 = left wing, +1 = right wing, 0 = none/legacy
  } deriving (Eq,Show)
data Wake = Wake
  { wakeVortices :: ![Vortex], wakePrevious :: ![Double], wakeClock :: !Double
  } deriving (Eq,Show)
data WakeSection = WakeSection
  { wakeTE :: !Vec3, wakeSpan :: !Vec3, wakeChord :: !Vec3
  , wakeWidth :: !Double, wakeChordLength :: !Double, wakeGamma :: !Double
  } deriving (Eq,Show)
emptyWake :: Wake
emptyWake=Wake [] [] 0

norm :: Vec3 -> Double
norm a=sqrt(G.dot a a)

-- Rosenhead-style core regularization of a finite Biot-Savart segment.
-- This is bounded even when a wing reverses through a recently shed vortex.
vortexVelocity :: Vortex -> Vec3 -> Vec3
vortexVelocity vortex =
  let corners=vortexCorners vortex
      core2=vortexCore vortex*vortexCore vortex+4*0.002*vortexAge vortex
      segment a b =
        let r0=G.sub b a
            regularizer=core2*G.dot r0 r0
        in \point ->
        let r1=G.sub point a; r2=G.sub point b
            cr=G.cross r1 r2
            denom=G.dot cr cr+regularizer
            direction=G.sub (G.scale(1/sqrt(G.dot r1 r1+core2))r1)
                            (G.scale(1/sqrt(G.dot r2 r2+core2))r2)
        in G.scale (vortexGamma vortex/(4*pi)*G.dot r0 direction/max 1e-20 denom) cr
      segments=zipWith segment corners (drop 1 corners++take 1 corners)
  in \point -> foldl' G.add (Vec3 0 0 0)(map ($point) segments)

-- Far-field cutoff, in multiples of a loop's own bounding radius. A closed
-- vortex loop is a dipole in the far field (~1/r^3): at distance d = k·R its
-- induced speed is ~1/k^2 of the near-loop value, so beyond k·R it sits below
-- the Rosenhead-core and 1.5 s age-truncation noise floor. Hard-skipping those
-- loops turns the O(vortices×strips) Biot-Savart sum into a cheap per-point
-- distance pre-pass plus a handful of exact near-loop evaluations.
farFieldCutoff :: Double
farFieldCutoff = 10

-- | Bounding sphere of a vortex loop: centre and radius (max corner distance
-- from the centre). Rigid transport preserves the radius; the centre is
-- recomputed each step (cheap) because the loops move through the air frame.
vortexBounds :: Vortex -> (Vec3, Double)
vortexBounds vortex =
  let cs=vortexCorners vortex
      centre=G.scale (1/fromIntegral(length cs))(foldl' G.add (Vec3 0 0 0) cs)
      radius=foldl' max 0 (map (norm . G.sub centre) cs)
  in (centre,radius)

wakeVelocity :: Wake -> Vec3 -> Vec3
wakeVelocity wake =
  let bounded=[(vortexBounds v,vortexVelocity v)|v<-wakeVortices wake]
  in \point -> foldl' G.add (Vec3 0 0 0)
       [kernel point
       |((centre,radius),kernel)<-bounded
       ,norm(G.sub point centre)<=farFieldCutoff*radius]

rotateWake :: (Vec3 -> Vec3) -> Wake -> Wake
rotateWake rotate wake=wake {wakeVortices=map(\v->v {vortexCorners=map rotate(vortexCorners v)})(wakeVortices wake)}

-- Sections are spanwise patches in consistently oriented (+body Y) order.
-- A positive lift circulation change sheds positive spanwise vorticity;
-- its near field opposes startup and can assist the following reversal.
-- Close the loop downstream: this is a compact near-wake approximation,
-- not a free-wake panel solver or an additional steady induced-drag model.
advanceWake :: Double -> Vec3 -> Vec3 -> Double -> Vec3 -> Vec3
            -> [WakeSection] -> [WakeSection] -> Wake -> Wake
advanceWake dt originVelocity bodyRates halfSpan leftWind rightWind leftSections rightSections old =
  let elapsed=wakeClock old+dt
      emit=elapsed>=1/120
      sections=leftSections++rightSections
      nLeft=length leftSections
      previous=take(length sections)(wakePrevious old++repeat 0)
      sideOf i=if i<nLeft then (-1) else 1
      shed i section oldGamma =
        let c=wakeChordLength section
            a=G.sub (wakeTE section)(G.scale(0.5*wakeWidth section)(wakeSpan section))
            b=G.add (wakeTE section)(G.scale(0.5*wakeWidth section)(wakeSpan section))
            aft=G.scale (-2*c)(wakeChord section)
        in Vortex [a,b,G.add b aft,G.add a aft] (wakeGamma section-oldGamma) (0.15*c) 0 (sideOf i)
      fresh=if emit then filter ((>1e-7).abs.vortexGamma)(zipWith3 shed [0..] sections previous) else []
      sideWind side=if side<0 then leftWind else if side>0 then rightWind else Vec3 0 0 0
      drift side=G.sub originVelocity (sideWind side)
      move v=v {vortexCorners=map (transportVector dt bodyRates . (`G.sub` G.scale dt (drift (vortexSide v))))(vortexCorners v)
               ,vortexAge=vortexAge v+dt}
      live v=vortexAge v<1.5 && any ((<3*halfSpan).norm)(vortexCorners v)
      moved=filter live(map move(wakeVortices old++fresh))
  in Wake moved (if emit then map wakeGamma sections else previous)
       (if emit then elapsed-fromIntegral(floor(elapsed*120)::Int)/120 else elapsed)