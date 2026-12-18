{-# LANGUAGE OverloadedStrings #-}
module Main (main) where

import Born2Flap.Math.Types ( Vec3(..) )
import Born2Flap.Math.Model ( duneModel, duneBackModel )
import Born2Flap.Math.Firmware
  ( PilotInput(..), pilotToRc, defaultFirmwareParams, FirmwareParams(..) )
import Born2Flap.Math.Servo
  ( servoFromNominal, defaultBatterySpec )
import Born2Flap.Math.FirmwareVehicle
  ( FirmwareVehicleState(..), defaultFirmwareVehicleState, stepFirmwareVehicleQuad )
import Born2Flap.Math.Vehicle ( VehicleOutput(..), stripPosition )

tip :: FirmwareVehicleState -> (Vec3, Vec3, Vec3, Vec3)
tip st =
  ( stripPosition (last (fvLeftStrips st))
  , stripPosition (last (fvRightStrips st))
  , stripPosition (last (fvBackStripsL st))
  , stripPosition (last (fvBackStripsR st)) )

cm :: Vec3 -> (Double, Double, Double)
cm (Vec3 a b c) = (a * 100, b * 100, c * 100)

mag :: Vec3 -> Double
mag (Vec3 a b c) = sqrt (a*a + b*b + c*c)

finiteV :: Double -> Bool
finiteV v = not (isNaN v || isInfinite v)

main :: IO ()
main = do
  putStrLn "== dune zero-stroke strip tip positions (body cm) =="
  let servo = servoFromNominal "dune" 857 1.332 20
      battery = defaultBatterySpec
      params = defaultFirmwareParams { fwFlapBaseFreqDh = 32, fwPhaseShiftDeg = 180 }
      bodyUp = Vec3 0 0 1
      pilot = PilotInput 0.3 0 0 0 0.0 0.0 False
      rc = pilotToRc pilot
      (_, st1) = stepFirmwareVehicleQuad 0.100 0.001 False rc params servo battery
                   duneModel duneBackModel 0.001 (Vec3 0 0 0) (Vec3 0 0 0) 50 bodyUp
                   defaultFirmwareVehicleState
      (fl, fr, bl, br) = tip st1
  putStrLn $ "FRONT-LEFT  tip " ++ show (cm fl)
  putStrLn $ "FRONT-RIGHT tip " ++ show (cm fr)
  putStrLn $ "BACK-LEFT   tip " ++ show (cm bl)
  putStrLn $ "BACK-RIGHT  tip " ++ show (cm br)

  putStrLn "== crash hunt: ramp velocity 0..40 m/s + pitch/yaw + full throttle =="
  let dt = 0.001
      huntStep st th ph vx vy pr yr =
        let p = PilotInput th 0.8 0.8 0.6 0.5 ph False
            rc' = pilotToRc p
            (out, st') = stepFirmwareVehicleQuad 0.100 0.001 False rc' params servo battery
                           duneModel duneBackModel dt (Vec3 vx vy 0) (Vec3 0 pr yr) 50 bodyUp st
            f = mag (totalForceN out)
            m = mag (totalMomentNm out)
            bad = outputFlags out /= 0 || not (finiteV f && finiteV m)
        in (f, m, bad, st')
      loop i (mxF, mxM, bad, st)
        | i >= 4000 = (mxF, mxM, bad, st)
        | otherwise =
            let vx = fromIntegral i * 0.01
                vy = if i `mod` 3 == 0 then 6 else 0
                pr = if i > 500 then 8 else 0
                yr = if i > 1000 then 5 else 0
                th = if i < 100 then 0.3 else 1.0
                (f, m, b, st') = huntStep st th 0.5 vx vy pr yr
            in loop (i+1) (max mxF f, max mxM m, bad || b, st')
      (mxf, mxm, bad, _) = loop 0 (0, 0, False, defaultFirmwareVehicleState)
  putStrLn $ "max |F| = " ++ show mxf ++ " N   max |M| = " ++ show mxm ++ " Nm   non-finite/abort = " ++ show bad
  putStrLn "DUNE DIAG DONE"