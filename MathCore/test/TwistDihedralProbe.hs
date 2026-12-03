{-# LANGUAGE OverloadedStrings #-}
-- TwistDihedralProbe: does aeroelastic washout (nose-down on downstroke)
-- couple into net DIHEDRAL on the forward-swept outer handwing (vs the old
-- back-swept delta)? Measures, over a driven flap cycle at 6 m/s 2.5 Hz:
--   1. mean section-normal y-tilt (dihedral sign) split down/upstroke
--   2. mean roll moment Mx vs body sideslip vy  (C_l_beta direction)
-- For the RIGHT wing (side=+1) a normal tilting INWARD (normal_y<0) = dihedral.
module Main (main) where

import Numeric (showFFloat)
import Born2Flap.Math.Types ( Vec3(..) )
import Born2Flap.Math.Vehicle
  ( addVec, scaleVec, zeroVec, VehicleInput(..), StripState(..), StripResult(..)
  , initialStrips, prepareWingSystem, wingInitialRates, wingTrialMotion
  , wingElasticResidual )
import Born2Flap.Math.Model ( kestrelModel, mkWingModel, WingModel(..) )
import Born2Flap.Math.Structure ( SparInventory(..), kestrelSpars )
import Born2Flap.Math.RollDynamics ( solveImplicitSystem )

vx_, vy_, vz_ :: Vec3 -> Double
vx_ (Vec3 a _ _) = a
vy_ (Vec3 _ b _) = b
vz_ (Vec3 _ _ c) = c

f3 :: Double -> String
f3 v = showFFloat (Just 5) v ""

dt :: Double
dt = 1.0 / 240.0
freq :: Double
freq = 2.5

mkModel :: Double -> WingModel
mkModel ts = mkWingModel "kestrel-twist" (wmWing kestrelModel)
  (kestrelSpars { siBendScale = 3.6, siTwistScale = ts }) 0.050

wingStepM :: WingModel -> VehicleInput -> Double -> Double -> Double -> Double -> [StripState] -> [StripResult]
wingStepM model input p side stroke rate states =
  let system = prepareWingSystem True side stroke rate input model 0 0 0 states
      (vb,vt) = wingInitialRates system
      trial (b,t) = wingTrialMotion system (Vec3 p 0 0) zeroVec rate rate (b,t)
      residual [b,t] = let (rb,rt) = wingElasticResidual system (b,t) (trial (b,t)) in [rb,rt]
      residual _ = error "elastic coordinate count"
  in case solveImplicitSystem residual [vb,vt] of
       Just [b,t] -> trial (b,t)
       _          -> error "elastic solve did not converge"

-- normalAt extracts the section normal (4th of resultFrame) of the OUTERMOST
-- strip (highest index = tip, where the forward-swept handwing lives).
normalAt :: [StripResult] -> Vec3
normalAt rs = let (_,_,_,n,_,_) = resultFrame (last rs) in n

bendSlopeAt :: [StripResult] -> Double
bendSlopeAt rs = stripBendSlope (resultState (last rs))

bendAt :: [StripResult] -> Double
bendAt rs = stripBendM (resultState (last rs))

data Budget = Budget { bNyD, bNyU, bTwD, bTwU, bN, bMx, bBsD, bBsU :: Double }

budget :: WingModel -> Double -> Double -> Double -> Double -> Double -> Budget
budget model vx0 vy p side amp =
  let input = VehicleInput dt (Vec3 vx0 vy 0) zeroVec 0 0 0 0 1000 (Vec3 0 0 1)
      stepsPerCycle = max 4 (round (1.0 / (freq * dt))) :: Int
      phase t = amp * sin (2 * pi * freq * t)
      rate t = amp * 2 * pi * freq * cos (2 * pi * freq * t)
      go i t st nyd nyu twd twu nd nu mx bsd bsu | i <= 0 =
        Budget (nyd/max 1 nd) (nyu/max 1 nu) (twd/max 1 nd) (twu/max 1 nu)
               (fromIntegral (stepsPerCycle*3)) mx (bsd/max 1 nd) (bsu/max 1 nu)
        | otherwise =
        let r = rate t
            rs = wingStepM model input p side (phase t) r st
            st' = map resultState rs
            ny = vy_ (normalAt rs)
            tw = stripTwistAero (last st')
            bs = bendSlopeAt rs
            down = r < 0
            mx' = sum [vx_ (resultMoment r') | r' <- rs]
        in go (i-1) (t+dt) st'
             (if down then nyd+ny else nyd) (if down then nyu else nyu+ny)
             (if down then twd+tw else twd) (if down then twu else twu+tw)
             (if down then nd+1 else nd) (if down then nu else nu+1)
             (mx+mx')
             (if down then bsd+bs else bsd) (if down then bsu else bsu+bs)
  in go (stepsPerCycle*3) 0 initialStrips 0 0 0 0 0 0 0 0 0

main :: IO ()
main = do
  putStrLn "=== twist->dihedral: tip normal y-tilt (deg, right wing, <0=inward=dihedral) ==="
  putStrLn "  ts     nyD(deg)  nyU(deg)  net(deg)  twD(deg)  twU(deg)  bendSlopeD  bendSlopeU"
  mapM_ runA [2.1, 4.2, 8.4]
  putStrLn "=== roll moment Mx vs sideslip vy during flap (side=-1) ==="
  putStrLn "  vy(m/s)   meanMx"
  mapM_ (\vy -> putStrLn $ "  " ++ f3 vy ++ "   " ++ f3 (bMx (budget (mkModel 4.2) 6 vy 0 (-1) (20.16*pi/180))))
        [-3, -1.5, 0, 1.5, 3]
  where
    runA ts = do
      let b = budget (mkModel ts) 6 0 0 1 (20.16*pi/180)
          rad = 180/pi
          nyD = atan (bNyD b) * rad   -- tan = ny/nz ~ ny (nz~1)
          nyU = atan (bNyU b) * rad
      putStrLn $ "  " ++ f3 ts ++ "  " ++ f3 nyD ++ "  " ++ f3 nyU
        ++ "  " ++ f3 (nyD+nyU) ++ "  " ++ f3 (bTwD b*rad) ++ "  " ++ f3 (bTwU b*rad)
        ++ "  " ++ f3 (bBsD b) ++ "  " ++ f3 (bBsU b)