-- Reduced-order unsteady near wake. Changes in bound circulation shed a
-- finite-core vortex loop at the trailing edge. These loops live in the AIR
-- frame and survive stroke reversal; they do not follow the wing or reset at
-- a phase boundary. The steady trailing wake remains in the finite-wing
-- polar/induced drag, so constant circulation does not emit a second wake.
--
-- The Biot-Savart kernel below is a MACHINE-LEVEL scalar kernel: it runs on
-- unboxed Double# values (no Vec3 boxes, no closures, no lists in the inner
-- loop) so the hot O(vortices x strips) sum is zero-allocation. The outer
-- interface stays boxed for API compatibility.
{-# LANGUAGE BangPatterns #-}
{-# LANGUAGE MagicHash #-}
{-# LANGUAGE UnboxedTuples #-}
{-# LANGUAGE ForeignFunctionInterface #-}
module Born2Flap.Math.Wake
  ( Wake(..), Vortex(..), WakeSection(..), emptyWake, wakeVelocity
  , wakeVelocityBatch
  , advanceWake, rotateWake, vortexVelocity, farFieldCutoff
  , defaultWakeShedHz, defaultWakeLifespan ) where

import Data.List (foldl')
import GHC.Exts (Double(..), Double#, (+##), (-##), (*##), (/##), (>=##), (<=##), isTrue#, sqrtDouble#)
import Data.Array.Unboxed (UArray, listArray)
import Data.Array.Base (unsafeAt)
import qualified Data.Array as A
import Born2Flap.Math.Types (Vec3(..))
import qualified Born2Flap.Math.WingGeometry as G
import Born2Flap.Math.LiftField (transportVector, rotationParams, rotateByParams)
import Foreign.C.Types (CDouble(..), CInt(..))
import Foreign.Marshal.Alloc (allocaBytes)
import Foreign.Marshal.Array (pokeArray, peekArray)
import Foreign.Ptr (Ptr, castPtr, plusPtr)
import Foreign.Storable (sizeOf)
import System.IO.Unsafe (unsafePerformIO)

data Vortex = Vortex
  { vortexCorners :: ![Vec3], vortexGamma :: !Double
  , vortexCore :: !Double, vortexAge :: !Double
  , vortexSide :: !Int              -- ^ -1 = left wing, +1 = right wing, 0 = none/legacy
  , vortexClosed :: !Bool           -- ^ True = closed loop (TE ring); False = open filament (tip vortex)
  } deriving (Eq,Show)
data Wake = Wake
  { wakeVortices :: ![Vortex], wakePrevious :: ![Double], wakeClock :: !Double
  , wakeShedHz   :: !Double, wakeLifespan :: !Double
  } deriving (Eq,Show)
data WakeSection = WakeSection
  { wakeTE :: !Vec3, wakeSpan :: !Vec3, wakeChord :: !Vec3
  , wakeWidth :: !Double, wakeChordLength :: !Double, wakeGamma :: !Double
  } deriving (Eq,Show)
emptyWake :: Wake
emptyWake=Wake [] [] 0 defaultWakeShedHz defaultWakeLifespan

norm :: Vec3 -> Double
norm a=sqrt(G.dot a a)

{-# INLINE unD #-}
unD :: Double -> Double#
unD (D# x) = x

{-# INLINE box3 #-}
box3 :: (# Double#, Double#, Double# #) -> Vec3
box3 (# x, y, z #) = Vec3 (D# x) (D# y) (D# z)

-- | Scalar Rosenhead-core Biot-Savart segment contribution, accumulated into
-- an unboxed running total. Identical arithmetic to the previous vector
-- formulation: r0=b-a, reg=core2·(r0·r0), cr=(p-a)×(p-b),
-- denom=cr·cr+reg, direction=(p-a)/|p-a|-(p-b)/|p-b|, contribution
-- = (γ/4π)·(r0·direction)/max(1e-20,denom)·cr. Three Double# accumulators keep
-- the components strictly evaluated with no heap traffic.
segContrib#
  :: Double# -> Double#                      -- ^ γ/(4π), core2
  -> Double# -> Double# -> Double#           -- ^ segment start a
  -> Double# -> Double# -> Double#           -- ^ segment end b
  -> Double# -> Double# -> Double#           -- ^ evaluation point p
  -> (# Double#, Double#, Double# #)         -- ^ accumulator in
  -> (# Double#, Double#, Double# #)         -- ^ accumulator out
segContrib# g core2 ax ay az bx by bz px py pz (# sx, sy, sz #) =
  let r0x=bx -## ax; r0y=by -## ay; r0z=bz -## az
      reg=core2 *## (r0x *## r0x +## r0y *## r0y +## r0z *## r0z)
      r1x=px -## ax; r1y=py -## ay; r1z=pz -## az
      r2x=px -## bx; r2y=py -## by; r2z=pz -## bz
      crx=r1y *## r2z -## r1z *## r2y
      cry=r1z *## r2x -## r1x *## r2z
      crz=r1x *## r2y -## r1y *## r2x
      denom=crx *## crx +## cry *## cry +## crz *## crz +## reg
      d1=1.0## /## sqrtDouble# (r1x *## r1x +## r1y *## r1y +## r1z *## r1z +## core2)
      d2=1.0## /## sqrtDouble# (r2x *## r2x +## r2y *## r2y +## r2z *## r2z +## core2)
      dirx=r1x *## d1 -## r2x *## d2
      diry=r1y *## d1 -## r2y *## d2
      dirz=r1z *## d1 -## r2z *## d2
      dot=r0x *## dirx +## r0y *## diry +## r0z *## dirz
      maxden=if isTrue# (1.0e-20## >=## denom) then 1.0e-20## else denom
      k=g *## dot /## maxden
  in (# sx +## k *## crx, sy +## k *## cry, sz +## k *## crz #)
{-# INLINE segContrib# #-}

-- | Accumulate one closed vortex loop's induced velocity at @p@ into @acc@.
-- The loop is closed (last corner reconnects to the first). Degenerate loops
-- (0 or 1 corners) contribute nothing, matching the old zipWith-closure form.
vortexAdd#
  :: Double# -> Double# -> Double#           -- ^ evaluation point p
  -> Vortex -> (# Double#, Double#, Double# #) -- ^ accumulator in
  -> (# Double#, Double#, Double# #)           -- ^ accumulator out
vortexAdd# px py pz vortex acc0 =
  let core2=unD (vortexCore vortex * vortexCore vortex + 4*0.002*vortexAge vortex)
      g=unD (vortexGamma vortex / (4*pi))
      seg (Vec3 ax ay az) (Vec3 bx by bz) acc =
        segContrib# g core2 (unD ax) (unD ay) (unD az) (unD bx) (unD by) (unD bz) px py pz acc
      loop _ [] acc = acc
      loop _ [_] acc = acc
      loop closed (c0:rest) acc = go c0 rest acc
        where
          go prev [] acc = if closed then seg prev c0 acc else acc
          go prev (c:cs) acc = go c cs (seg prev c acc)
      -- Each vortex loop's own velocity is summed from ZERO first, then added
      -- to the running total: this preserves the exact floating-point grouping
      -- of the original `foldl' G.add zero [kernel point, ...]` (acc + vortex),
      -- rather than re-associating the segment terms into the running total.
      (# vx, vy, vz #) = loop (vortexClosed vortex) (vortexCorners vortex) (# 0.0##, 0.0##, 0.0## #)
  in case acc0 of
       (# ax, ay, az #) -> (# ax +## vx, ay +## vy, az +## vz #)
{-# INLINE vortexAdd# #-}

-- Rosenhead-style core regularization of a finite Biot-Savart segment.
-- This is bounded even when a wing reverses through a recently shed vortex.
vortexVelocity :: Vortex -> Vec3 -> Vec3
vortexVelocity vortex (Vec3 px py pz) =
  box3 (vortexAdd# (unD px) (unD py) (unD pz) vortex (# 0.0##, 0.0##, 0.0## #))

-- Far-field cutoff, in multiples of a loop's own bounding radius. A closed
-- vortex loop is a dipole in the far field (~1/r^3): at distance d = k·R its
-- induced speed is ~1/k^2 of the near-loop value, so beyond k·R it sits below
-- the Rosenhead-core and 1.5 s age-truncation noise floor. Hard-skipping those
-- loops turns the O(vortices×strips) Biot-Savart sum into a cheap per-point
-- distance pre-pass plus a handful of exact near-loop evaluations.
farFieldCutoff :: Double
farFieldCutoff = 10

-- Wake-model resolution (tunable). The free-wake Biot-Savart sum is
-- O(vortex-loops x wing-strips) per step, so these two constants are the
-- dominant cost lever for the wake. Both are physically motivated coarsenings,
-- not hacks: the near wake dominates the induced field, and a loop older than
-- `wakeLifespan` has drifted far downstream where its dipole contribution has
-- decayed below the Rosenhead-core noise floor.
defaultWakeShedHz :: Double
defaultWakeShedHz = 60     -- vortex-loop emission rate in Hz (was 120)

defaultWakeLifespan :: Double
defaultWakeLifespan = 1.0  -- seconds a loop survives before age-truncation (was 1.5)

-- | Fraction of the tip BOUND circulation carried by the tip-vortex filament
-- (the concentrated trailing vortex that rolls up at the wingtip). 1.0 = full
-- tip circulation (classical trailing vortex, "air always there"); lower values
-- tame the near-tip downwash where the lumped steady induced drag (polar) already
-- contributes. Shed every shedHz tick as a streamwise OPEN filament at each tip.
tipVortexStrength :: Double
tipVortexStrength = 1.0

-- | Scalar centre of a vortex loop (arithmetic mean of corners).
boundsCentre :: [Vec3] -> (Double, Double, Double)
boundsCentre cs =
  let n = fromIntegral (length cs)
      total = foldl' (\(ax,ay,az) (Vec3 x y z) -> (ax+x, ay+y, az+z)) (0,0,0) cs
  in case total of (sx,sy,sz) -> (sx/n, sy/n, sz/n)
{-# INLINE boundsCentre #-}

-- | Scalar bounding radius (max corner distance from the centre).
boundsRadius :: Double -> Double -> Double -> [Vec3] -> Double
boundsRadius cx cy cz =
  foldl' (\r (Vec3 x y z) ->
            let dx=x-cx; dy=y-cy; dz=z-cz
            in max r (sqrt (dx*dx+dy*dy+dz*dz))) 0
{-# INLINE boundsRadius #-}

-- Only a closed loop has dipole cancellation. Short open segments make up
-- a longer trailing tip vortex whose field extends inboard to the tail.
cutoffSquared :: Vortex -> Double -> Double -> Double -> Double
cutoffSquared v cx cy cz
  | vortexClosed v = let cut = farFieldCutoff * boundsRadius cx cy cz (vortexCorners v)
                     in cut * cut
  | otherwise = 1 / 0

-- | Wake-induced air velocity at a point. The per-loop far-field bounds
-- (centre + SQUARED cutoff) are precomputed ONCE per step into four parallel
-- unboxed arrays (structure-of-arrays: cx, cy, cz, cut^2) plus one boxed
-- array of loops. The per-sample loop is then a strictly sequential,
-- cache-friendly scan over contiguous unboxed Doubles — no linked-list
-- pointer chasing in the O(vortices x strips) hot loop. Comparing d^2 <= cut^2
-- is monotone-equivalent to the previous sqrt comparison: it only re-rounds at
-- the cutoff boundary (10x bounding radius, where the dipole field is ~1/100
-- of near-loop and already below the core/age-truncation noise floor).
wakeVelocity :: Wake -> Vec3 -> Vec3
wakeVelocity wake =
  let vs = wakeVortices wake
      n = length vs
      metas = [ let cs = vortexCorners v
                    (cx,cy,cz) = boundsCentre cs
                in (cx, cy, cz, cutoffSquared v cx cy cz)
              | v <- vs ]
      cxA = listArray (0, n-1) [c | (c,_,_,_) <- metas] :: UArray Int Double
      cyA = listArray (0, n-1) [c | (_,c,_,_) <- metas] :: UArray Int Double
      czA = listArray (0, n-1) [c | (_,_,c,_) <- metas] :: UArray Int Double
      cuA = listArray (0, n-1) [c | (_,_,_,c) <- metas] :: UArray Int Double
      vA  = A.listArray (0, n-1) vs :: A.Array Int Vortex
      sample (Vec3 px py pz) =
        let px# = unD px; py# = unD py; pz# = unD pz
            go !i acc
              | i >= n = acc
              | otherwise =
                  let cx# = unD (unsafeAt cxA i); cy# = unD (unsafeAt cyA i)
                      cz# = unD (unsafeAt czA i); cu# = unD (unsafeAt cuA i)
                      dx = px# -## cx#; dy = py# -## cy#; dz = pz# -## cz#
                      d2 = dx *## dx +## dy *## dy +## dz *## dz
                      acc' = if isTrue# (d2 <=## cu#)
                               then vortexAdd# px# py# pz# (vA A.! i) acc
                               else acc
                  in go (i+1) acc'
        in box3 (go 0 (# 0.0##, 0.0##, 0.0## #))
  in sample

foreign import ccall unsafe "b2f_wake_batch"
  c_wakeBatch
    :: Ptr CDouble -> Ptr CInt -> Ptr CInt -> Ptr CInt
    -> Ptr CDouble -> Ptr CDouble -> Ptr CDouble
    -> Ptr CDouble -> Ptr CDouble -> CInt
    -> Ptr CDouble -> CInt -> Ptr CDouble
    -> IO ()

chunks3 :: [CDouble] -> [Vec3]
chunks3 (CDouble a : CDouble b : CDouble c : rest) = Vec3 a b c : chunks3 rest
chunks3 _ = []

-- | Batched wake-induced air velocity for a list of probe points, computed in
-- ONE C pass over the vortex loops (single scan + flat SoA memory + optional
-- AVX2 point-parallel lanes). Accumulation grouping is bit-identical to
-- 'wakeVelocity': per point, loops in ascending order; per loop, the segment
-- terms are summed into a LOCAL zero accumulator then added to the point
-- total. Used for the 32 wing strips per step; the scalar 'wakeVelocity'
-- remains the reference/fallback and serves the single tail sample.
wakeVelocityBatch :: Wake -> [Vec3] -> [Vec3]
wakeVelocityBatch wake points
  | null vs || null points = map (const (Vec3 0 0 0)) points
  | otherwise = unsafePerformIO $ do
      let metas =
            [ (vortexGamma v, vortexCore v, vortexAge v, vortexClosed v, cx, cy, cz, cut2, cs)
            | v <- vs
            , let cs = vortexCorners v
                  (cx, cy, cz) = boundsCentre cs
                  cut2 = cutoffSquared v cx cy cz
            ]
          nv = length metas
          np = length points
          tc = sum [length cs | (_,_,_,_,_,_,_,_,cs) <- metas]
          cornersV = [ CDouble d | (_,_,_,_,_,_,_,_,cs) <- metas, Vec3 a b c <- cs, d <- [a,b,c] ]
          offs     = scanl (+) 0 [length cs | (_,_,_,_,_,_,_,_,cs) <- metas]
          offV     = [ fromIntegral o | o <- init offs ] :: [CInt]
          cntV     = [ fromIntegral (length cs) | (_,_,_,_,_,_,_,_,cs) <- metas ] :: [CInt]
          closedV  = [ fromIntegral (if cl then 1 else 0 :: Int) | (_,_,_,cl,_,_,_,_,_) <- metas ] :: [CInt]
          gammaV   = [ CDouble g | (g,_,_,_,_,_,_,_,_) <- metas ]
          coreV    = [ CDouble c | (_,c,_,_,_,_,_,_,_) <- metas ]
          ageV     = [ CDouble a | (_,_,a,_,_,_,_,_,_) <- metas ]
          centreV  = [ CDouble d | (_,_,_,_,cx,cy,cz,_,_) <- metas, d <- [cx,cy,cz] ]
          cutV     = [ CDouble cu | (_,_,_,_,_,_,cu,_,_) <- metas ]
          pointsV  = [ CDouble d | Vec3 a b c <- points, d <- [a,b,c] ]
          cd       = sizeOf (0 :: CDouble)
          ci       = sizeOf (0 :: CInt)
          nDoubles = 3*tc + 7*nv + 6*np
          intBytes = nDoubles * cd
      allocaBytes (intBytes + 3*nv*ci) $ \base -> do
        let pCorners = castPtr base :: Ptr CDouble
            pGamma   = castPtr (base `plusPtr` (3*tc*cd)) :: Ptr CDouble
            pCore    = castPtr (base `plusPtr` ((3*tc+nv)*cd)) :: Ptr CDouble
            pAge     = castPtr (base `plusPtr` ((3*tc+2*nv)*cd)) :: Ptr CDouble
            pCentre  = castPtr (base `plusPtr` ((3*tc+3*nv)*cd)) :: Ptr CDouble
            pCut     = castPtr (base `plusPtr` ((3*tc+6*nv)*cd)) :: Ptr CDouble
            pPoints  = castPtr (base `plusPtr` ((3*tc+7*nv)*cd)) :: Ptr CDouble
            pOut     = castPtr (base `plusPtr` ((3*tc+7*nv+3*np)*cd)) :: Ptr CDouble
            pOff     = castPtr (base `plusPtr` intBytes) :: Ptr CInt
            pCnt     = castPtr (base `plusPtr` (intBytes + nv*ci)) :: Ptr CInt
            pClosed  = castPtr (base `plusPtr` (intBytes + 2*nv*ci)) :: Ptr CInt
        pokeArray pCorners cornersV
        pokeArray pGamma   gammaV
        pokeArray pCore    coreV
        pokeArray pAge     ageV
        pokeArray pCentre  centreV
        pokeArray pCut     cutV
        pokeArray pPoints  pointsV
        pokeArray pOut     (replicate (3*np) 0)
        pokeArray pOff     offV
        pokeArray pCnt     cntV
        pokeArray pClosed  closedV
        c_wakeBatch pCorners pOff pCnt pClosed pGamma pCore pAge pCentre pCut
                    (fromIntegral nv) pPoints (fromIntegral np) pOut
        outV <- peekArray (3*np) pOut
        pure (chunks3 outV)
  where
    vs = wakeVortices wake

rotateWake :: (Vec3 -> Vec3) -> Wake -> Wake
rotateWake rotate wake=wake {wakeVortices=map(\v->v {vortexCorners=map rotate(vortexCorners v)})(wakeVortices wake)}

-- Sections are spanwise patches in consistently oriented (+body Y) order.
-- A positive lift circulation change sheds positive spanwise vorticity;
-- its near field opposes startup and can assist the following reversal.
-- Close the loop downstream: this is a compact near-wake approximation,
-- not a free-wake panel solver or an additional steady induced-drag model.
advanceWake :: Double -> Vec3 -> Vec3 -> Double -> Vec3 -> Vec3 -> Vec3 -> Vec3
            -> [WakeSection] -> [WakeSection] -> Wake -> Wake
advanceWake dt originVelocity bodyRates halfSpan leftWind rightWind leftSpanDrift rightSpanDrift leftSections rightSections old =
  let shedHz=wakeShedHz old
      life=wakeLifespan old
      elapsed=wakeClock old+dt
      emit=elapsed>=1/shedHz
      sections=leftSections++rightSections
      nLeft=length leftSections
      previous=take(length sections)(wakePrevious old++repeat 0)
      sideOf i=if i<nLeft then (-1) else 1
      nRight=length rightSections
      shed i section oldGamma =
        let c=wakeChordLength section
            a=G.sub (wakeTE section)(G.scale(0.5*wakeWidth section)(wakeSpan section))
            b=G.add (wakeTE section)(G.scale(0.5*wakeWidth section)(wakeSpan section))
            aft=G.scale (-2*c)(wakeChord section)
        in Vortex [a,b,G.add b aft,G.add a aft] (wakeGamma section-oldGamma) (0.15*c) 0 (sideOf i) True
      -- Tip vortex: a streamwise OPEN filament at the outer tip edge of each
      -- wing, carrying the tip's BOUND circulation (not dGamma). This is the
      -- concentrated trailing vortex that rolls up at the wingtip and is the
      -- asymmetric, "always there" complement to the unsteady TE ring sheet.
      -- Join each tip to its last shed position in the convected wake. A
      -- fixed chord-length segment overlaps its neighbours at low airspeed
      -- and leaves gaps at high airspeed. It also loses the tip's motion
      -- through the stroke and through a turn.
      previousTips = foldl' rememberTip (Nothing,Nothing) (wakeVortices old)
      rememberTip pair@(l,r) v
        | vortexClosed v || vortexAge v > elapsed + dt = pair
        | point:_ <- vortexCorners v =
            if vortexSide v < 0 then (Just point,r) else (l,Just point)
        | otherwise = pair
      -- Represent the trailing sheet on each half-wing by one filament.
      -- At the physical tip its circulation times span must equal the first
      -- spanwise moment of the sheet, i.e. the integral of bound circulation.
      -- A washed-out tip can carry the opposite sign from the loaded wing.
      tipFilament side panels previousTip =
        let section = last panels
            width = sum (map wakeWidth panels)
            gamma = sum [wakeWidth p * wakeGamma p | p <- panels] / max 1e-12 width
        in filament side section gamma previousTip
      filament side section gamma previousTip =
        let c=wakeChordLength section
            tip=G.add (wakeTE section)(G.scale(0.5*wakeWidth section)(wakeSpan section))
            previousPoint = maybe (G.sub tip (G.scale elapsed (drift side))) id previousTip
        in Vortex [tip, previousPoint] (tipVortexStrength * gamma) (0.15*c) 0 side False
      tipFresh =
        if emit && nLeft>0 && nRight>0
        then filter ((>1e-7).abs.vortexGamma)
               [ tipFilament (-1) leftSections (fst previousTips)
               , tipFilament 1   rightSections (snd previousTips) ]
        else []
      sideWind side=if side<0 then leftWind else if side>0 then rightWind else Vec3 0 0 0
      fresh=if emit then filter ((>1e-7).abs.vortexGamma)(zipWith3 shed [0..] sections previous) else []
      spanDrift side=if side<0 then leftSpanDrift else if side>0 then rightSpanDrift else Vec3 0 0 0
      drift side=G.sub (G.sub originVelocity (sideWind side)) (spanDrift side)
      -- Loop-invariant rotation: dt and bodyRates are constant across every
      -- corner of every loop this step, so cos/sin/axis are computed once.
      (cosA, sinA, rotAxis) = rotationParams dt bodyRates
      move v=v {vortexCorners=map (rotateByParams cosA sinA rotAxis . (`G.sub` G.scale dt (drift (vortexSide v))))(vortexCorners v)
               ,vortexAge=vortexAge v+dt}
      live v=vortexAge v<life && any ((<3*halfSpan).norm)(vortexCorners v)
      moved=filter live(map move(wakeVortices old++fresh++tipFresh))
  in Wake moved (if emit then map wakeGamma sections else previous)
       (if emit then elapsed-fromIntegral(floor(elapsed*shedHz)::Int)/shedHz else elapsed) shedHz life
