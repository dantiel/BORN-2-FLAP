module Main where
import Control.Exception (evaluate)
import Control.Monad (forM_)
import Text.Printf (printf)
import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Wake
import qualified Born2Flap.Math.WingGeometry as G
import Born2Flap.Math.FlexibleSpatial
import Born2Flap.Math.Vehicle
import Born2Flap.Math.Structure
import Born2Flap.Math.Planform
import Born2Flap.Math.Model
import Born2Flap.Math.Airframe
import Born2Flap.Math.FirmwareVehicle
import Born2Flap.Math.Firmware
import Born2Flap.Math.Servo

main = do
  let model = kestrelModel
      inertia = airframeInertia model 0.05 0.049
      (ix,iy,iz) = inertia
      flap :: Bool -> Double -> [(VehicleOutput, FirmwareVehicleState)]
      flap useWake rudder = take 300 (drop 1 (iterate (\(_,s) -> stepFirmwareVehicleWithMassInertia 0.05 ix False
                    defaultRcChannels { rcThrottle = 1500, rcFreq = 1500, rcRudder = rudder, rcAileron = 1500 }
                    defaultFirmwareParams defaultServoSpec defaultBatterySpec model (1/480)
                    (Vec3 6 0 0) zeroVec 1000 (Vec3 0 0 1) s)
                    (VehicleOutput zeroVec zeroVec 0 0 (-1) 0,
                     defaultFirmwareVehicleState { fvMassFrame = Just (0.049,iy,iz), fvWake = if useWake then fvWake defaultFirmwareVehicleState else emptyWake })))
      settled = drop 150
      yawRate run = sum [ z (fvSolvedBodyRates (snd st)) | st <- settled run ] / fromIntegral (length (settled run))
      hingeAsym run = sum [ fvLeftHingeTorqueNm (snd st) - fvRightHingeTorqueNm (snd st) | st <- settled run ] / fromIntegral (length (settled run))
      thrustAsym run = sum [ sum (fvLeftStripForceMag (snd st)) - sum (fvRightStripForceMag (snd st)) | st <- settled run ] / fromIntegral (length (settled run))
      wakeVelMean run = sum [ meanMag (fvLeftStrips (snd st)) - meanMag (fvRightStrips (snd st)) | st <- settled run ] / fromIntegral (length (settled run))
        where meanMag st = (sum (map (magnitude . stripWakeVelocity) st)) / fromIntegral (length st)
      runs = [ (lbl, flap on r) | (lbl,on,r) <- [ ("rudder=992 (center) ON ", True,  992)
                                               , ("rudder=992 (center) OFF", False, 992)
                                               , ("rudder=1811 (right)  ON ", True,  1811)
                                               , ("rudder=1811 (right)  OFF", False, 1811)
                                               , ("rudder=172  (left)   ON ", True,  172)
                                               , ("rudder=172  (left)   OFF", False, 172) ] ]
  evaluate (sum [ yawRate r | (_,r) <- runs ])
  printf "%-22s %10s %12s %12s %12s\n" ("run"::String) ("yawRate"::String) ("hingeAsym"::String) ("thrustAsym"::String) ("wakeVelAsym"::String)
  forM_ runs $ \(lbl, r) ->
    printf "%-22s %10.5f %12.5f %12.5f %12.5f\n" lbl (yawRate r) (hingeAsym r) (thrustAsym r) (wakeVelMean r)

  -- Upstroke vs downstroke wake velocity sign at the strip.
  let one = flap True 1500
      lastState = snd (last one)
      field = wakeVelocity (fvWake lastState)
      sampleStrips = fvLeftStrips lastState
      report = map (\s -> let v = field (stripPosition s) in (x v, y v, z v)) sampleStrips
  printf "left-strip wake velocity (x,y,z) sample, last step:\n"
  mapM_ (\(a,b,c) -> printf "  %.5f %.5f %.5f\n" a b c) (take 6 report)