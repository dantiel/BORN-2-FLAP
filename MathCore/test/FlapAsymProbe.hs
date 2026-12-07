{-# LANGUAGE OverloadedStrings #-}
-- FlapAsymProbe: step LEFT (-1) and RIGHT (+1) wings at the SAME flap angle
-- and rate (unison, no differential) and diff every strip's spanwise flow,
-- sweep, alpha, cl and force. Pinpoints the ~10% still-air flap asymmetry.
module Main (main) where

import Control.Monad (forM_)
import Text.Printf (printf)

import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Vehicle
  ( VehicleInput(..), StripState(..), StripResult(..)
  , initialStrips, stepCoupledWing )
import Born2Flap.Math.Model ( kestrelModel )

vx, vy, vz :: Vec3 -> Double
vx (Vec3 a _ _) = a
vy (Vec3 _ b _) = b
vz (Vec3 _ _ c) = c

dot :: Vec3 -> Vec3 -> Double
dot (Vec3 a b c) (Vec3 d e f) = a*d + b*e + c*f

mag :: Vec3 -> Double
mag (Vec3 a b c) = sqrt (a*a + b*b + c*c)

main :: IO ()
main = do
  let dt = 1/480
      flow = Vec3 6 0 0
      input = VehicleInput dt flow zeroV 0 0 0 0 1000 (Vec3 0 0 1)
      -- flap: mid-downstroke, strong rate (mirrors a driven stroke)
      stroke = (-0.3 :: Double)   -- rad (negative = down for right wing convention)
      rate   = (-15.0 :: Double)  -- rad/s (downstroke)
      zeroV  = Vec3 0 0 0
      side s = let (rs,_) = stepCoupledWing True s stroke rate 0 0 input kestrelModel (-2.3*pi/180) initialStrips
                   go i r = let st = resultState r
                                (_,ca,sa,n,vel,_) = resultFrame r
                                sv = dot vel sa
                                ts = mag vel
                                cV = dot vel ca
                                nV = dot vel n
                                al = atan2 (-nV) cV * 180/pi
                                magLift = mag (stripLift st)
                                magForce = mag (addV (addV (stripLift st) (stripDrag st)) (stripPressure st))
                            in (i, sv, sv/max 1e-6 ts, al, st, magLift, magForce)
               in zipWith go ([0..] :: [Int]) rs
      addV (Vec3 a b c) (Vec3 d e f) = Vec3 (a+d) (b+e) (c+f)
  printf "strip  svL      svR      sinL     sinR     alphaL   alphaR   clL      clR      FL       FR\n"
  let l = side (-1)
      r = side 1
  forM_ (zip l r) $ \((i,svL,ssL,aL,stL,flL,ffL),(_,svR,ssR,aR,stR,flR,ffR)) ->
    printf "%5d %+.4f %+.4f %+.4f %+.4f %+7.2f %+7.2f %+.4f %+.4f %.4f %.4f\n"
      i svL svR ssL ssR aL aR (stripCircCl stL) (stripCircCl stR) ffL ffR
  let totF rs = sum [ mag (addV (addV (stripLift (resultState x)) (stripDrag (resultState x))) (stripPressure (resultState x))) | x <- rs ]
      rollM rs = sum [ vx (stripMoment (resultState x)) | x <- rs ]
      (lr,_) = stepCoupledWing True (-1) stroke rate 0 0 input kestrelModel (-2.3*pi/180) initialStrips
      (rr,_) = stepCoupledWing True 1 stroke rate 0 0 input kestrelModel (-2.3*pi/180) initialStrips
  printf "TOTAL force L=%.5f R=%.5f  rollMoment L+R=%+.5f\n" (totF lr) (totF rr) (rollM lr + rollM rr)
  -- glide check (no flap) for reference
  let (lrg,_) = stepCoupledWing False (-1) 0 0 0 0 input kestrelModel (-2.3*pi/180) initialStrips
      (rrg,_) = stepCoupledWing False 1 0 0 0 0 input kestrelModel (-2.3*pi/180) initialStrips
  printf "GLIDE total force L=%.5f R=%.5f  rollMoment=%+.6f\n" (totF lrg) (totF rrg) (rollM lrg + rollM rrg)