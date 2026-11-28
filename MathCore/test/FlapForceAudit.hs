{-# LANGUAGE BangPatterns #-}
-- FlapForceAudit
--
-- Time-resolved aerodynamic force on one wing during a prescribed sinusoidal
-- dihedral flap (pure parallel flapping about the body X axis), at cruise.
-- This is the "our model" half of the V:\\aero-eval-rig flapping comparison
-- against the external unsteady VLM (Ptera).
--
-- The stroke angle is the flap (dihedral) angle: negative stroke = wing below
-- the horizontal = ANHEDRAL pose. State (Wagner circulatory lag, separation,
-- LEV, elastic bend/twist) is carried through the cycle via stepCoupledWing.
--
-- Output columns (stdout, redirect to CSV):
--   t [s], stroke [deg], strokeRate [rad/s], Fx, Fy, Fz [N]
--   body frame: +x forward, +y right, +z up  (right wing only; symmetric
--   flap => total = 2*Fx, 2*Fz, Fy cancels).
module Main (main) where

import Control.Monad (forM_, when)
import Data.List (foldl')
import System.IO (hPutStrLn, hSetEncoding, stdout, stderr, utf8)
import Text.Printf (hPrintf, printf)

import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Vehicle
  ( VehicleInput(..), StripState(..), StripResult(..)
  , initialStrips, stepCoupledWing, zeroVec, addVec, vx, vy, vz )
import Born2Flap.Math.Model ( kestrelModel )

dt :: Double
dt = 1.0 / 240.0

-- Cruise 8 m/s, zero body rates, zero incidence, far from ground.
cruiseInput :: VehicleInput
cruiseInput = VehicleInput dt (Vec3 8 0 0) zeroVec 0 0 0 0 1000 (Vec3 0 0 1)

-- Settle strip memory at the mean (stroke = 0) condition.
settle :: [StripState] -> [StripState]
settle = go (round (1.5 / dt) :: Int)
  where
    go 0 s = s
    go k s = go (k - 1) (snd (stepCoupledWing True 1 0 0 0 0 cruiseInput kestrelModel 0 s))

main :: IO ()
main = do
  hSetEncoding stdout utf8
  putStrLn "# t stroke_deg strokeRate_rads Fx Fy Fz maxSep"
  let fHz = 2.0
      ampDeg = 10.0
      omega = 2 * pi * fHz
      ampRad = ampDeg * pi / 180
      nCycles = 3
      nSteps = round (nCycles / fHz / dt) :: Int
      states0 = settle initialStrips
      go :: Int -> Double -> [StripState] -> IO ()
      go k t s
        | k >= nSteps = pure ()
        | otherwise = do
            let stroke = ampRad * sin (omega * t)
                rate = ampRad * omega * cos (omega * t)
                (rs, s') = stepCoupledWing True 1 stroke rate rate rate cruiseInput kestrelModel 0 s
                f = foldl' addVec zeroVec (map resultForce rs)
                sep = maximum (map (stripSeparation . resultState) rs)
            printf "%.6f %.6f %.6f %.6f %.6f %.6f %.4f\n"
              t (stroke * 180 / pi) rate (vx f) (vy f) (vz f) sep
            when (near 0.25 t || near 0.50 t) $ do
              hPutStrLn stderr ("--- diag t=" ++ show t ++ " rate=" ++ show rate)
              forM_ (zip [0 :: Int ..] rs) $ \(i, r) ->
                let (_, chordAxis, _spanAxis, normal, flow, flapVel) = resultFrame r
                    dot a b = vx a * vx b + vy a * vy b + vz a * vz b
                    alpha = atan2 (-dot flow normal) (dot flow chordAxis)
                    frac = (fromIntegral i + 0.5 :: Double) / 16.0
                in hPrintf stderr "  i=%d frac=%.3f flapZ=%+.4f alpha=%+.2fdeg Fz=%+.4f liftZ=%+.4f\n"
                     i frac (vz flapVel) (alpha * 180 / pi) (vz (resultForce r)) (vz (resultLift r))
            go (k + 1) (t + dt) s'
  go 0 0 states0
  where near target x = abs (x - target) < 0.006