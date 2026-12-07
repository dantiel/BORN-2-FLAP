{-# LANGUAGE OverloadedStrings #-}
module Main (main) where

import Born2Flap.Math.Types ( Vec3(..) )
import Born2Flap.Math.Firmware
  ( PilotInput(..), pilotToRc, defaultFirmwareParams, FirmwareParams(..)
  , FlightProfile(..) )
import Born2Flap.Math.Servo
  ( ServoSpec(..), BatterySpec(..), servoFromNominal, defaultBatterySpec )
import Born2Flap.Math.Model ( kestrelModel )
import Born2Flap.Math.FirmwareVehicle
  ( FirmwareVehicleState(..), defaultFirmwareVehicleState
  , stepFirmwareVehicleWithMassInertia )
import Born2Flap.Math.Servo ( servoAngleDeg )
import Control.Exception ( evaluate )

main :: IO ()
main = do
  putStrLn "crash repro (game tuning) start"
  let servo = servoFromNominal "kestrel-game" 857 1.332 20
      battery = defaultBatterySpec
        { batteryNominalVoltage = 8.4
        , batteryInternalResistanceOhm = 0.08
        , batteryCapacityAh = 1.3
        , batteryCRating = 30
        , batteryBurstCRating = 60
        }
      prof = (fwProfile defaultFirmwareParams)
        { profTailElevatorAngleDeg = -2.3
        , profGlideAngleDeg = -4
        , profStrokeFerocity = 50
        , profReturnFerocity = 50
        , profAileronScale = 40
        , profElevatorScale = 55
        , profRudderAmplitudeDiff = 100
        , profStrokeSkew = 0
        , profReturnSkew = 0
        , profFerocityShapeMix = 0
        , profThrottleThrustShapeMix = 0
        , profThrottleThrustExpo = 0
        , profAileronSkewMix = 0
        , profThrottleSkewRateMix = 0
        , profAileronSkewRateMix = 0
        , profElevatorFerocityMix = 0
        }
      params = defaultFirmwareParams
        { fwServoSpeedMs = 60000 / 857
        , fwFlapBaseFreqDh = 32
        , fwFlapCentreDeg = 0
        , fwVerticalMountIncidenceDeg = 4
        , fwProfile = prof
        }
      pilot = PilotInput 0.5 0 0 0 1.0 0.5 False
      rc = pilotToRc pilot
      dt = 0.001
      go i st
        | i >= 3 = putStrLn "ALL 3 CRASH-INPUT STEPS OK"
        | otherwise = do
            putStrLn ("step " ++ show i)
            let (out, st') = stepFirmwareVehicleWithMassInertia 0.065 0.001 False rc
                  params servo battery kestrelModel dt (Vec3 5 0 0) (Vec3 0 0 0)
                  50 (Vec3 0 0 1) st
                l = servoAngleDeg (fvServoLeft st')
                r = servoAngleDeg (fvServoRight st')
            evaluate (l, r)
            putStrLn ("  L=" ++ show l ++ "  R=" ++ show r)
            go (i + 1) st'
  go (0 :: Int) defaultFirmwareVehicleState
