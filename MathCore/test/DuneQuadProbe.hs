{-# LANGUAGE OverloadedStrings #-}
module Main (main) where

import Born2Flap.Math.Types ( Vec3(..) )
import Born2Flap.Math.Firmware
  ( PilotInput(..), pilotToRc, defaultFirmwareParams, FirmwareParams(..)
  , FlightProfile(..), RcChannels )
import Born2Flap.Math.Servo
  ( ServoSpec, BatterySpec(..), servoFromNominal, defaultBatterySpec )
import Born2Flap.Math.Model ( duneModel, duneBackModel )
import Born2Flap.Math.FirmwareVehicle
  ( FirmwareVehicleState(..), defaultFirmwareVehicleState
  , stepFirmwareVehicleQuad )
import Born2Flap.Math.Vehicle
  ( VehicleOutput(..), vx, vy, vz )
import Control.Exception ( evaluate )
import Control.Monad ( forM_ )

main :: IO ()
main = do
  putStrLn "dune quad-path probe (mount-angle fix + crash watch)"
  let servo = servoFromNominal "dune-game" 857 1.332 20
      battery = defaultBatterySpec
        { batteryNominalVoltage = 8.4
        , batteryInternalResistanceOhm = 0.08
        , batteryCapacityAh = 1.3
        , batteryCRating = 30
        , batteryBurstCRating = 60
        }
      params = defaultFirmwareParams
        { fwServoSpeedMs = 60000 / 857
        , fwFlapBaseFreqDh = 32
        , fwPhaseShiftDeg = 180   -- hard counter-beat (worst case for phase scale)
        }
      bodyUp = Vec3 0 0 1
      dt = 0.001
      -- Sweep the phase-shift RC modifier AND throttle across a flight slice,
      -- watching for any non-finite force/moment (the "crash").
      runPhase ph = go (0 :: Int) defaultFirmwareVehicleState
        where
          pilot = PilotInput 0.6 0 0 0 0.5 ph False
          rc = pilotToRc pilot
          go i st
            | i >= 300 = return True
            | otherwise = do
                let (out, st') = stepFirmwareVehicleQuad 0.100 0.001 False rc
                      params servo battery duneModel duneBackModel dt
                      (Vec3 6 0 0) (Vec3 0 0 0) 50 bodyUp st
                    Vec3 fx fy fz = totalForceN out
                    Vec3 mx my mz = totalMomentNm out
                    bad = any (\v -> isNaN v || isInfinite v || abs v > 1e6)
                              [fx, fy, fz, mx, my, mz]
                evaluate (fx, fy, fz, mx, my, mz)
                if bad
                  then do
                    putStrLn ("NON-FINITE at step " ++ show i ++ " phase=" ++ show ph)
                    putStrLn ("  F=" ++ show (fx, fy, fz) ++ "  M=" ++ show (mx, my, mz))
                    return False
                  else go (i + 1) st'
  results <- forM_ [0.0, 0.25, 0.5, 0.75, 1.0] $ \ph -> do
    ok <- runPhase ph
    putStrLn ("  phase=" ++ show ph ++ " -> " ++ if ok then "OK" else "FAIL")
  putStrLn "DUNE QUAD PROBE DONE"