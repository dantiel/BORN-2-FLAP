{-# LANGUAGE OverloadedStrings #-}
-- TurnWakeAudit: isolate the FREE WAKE's contribution to a held (coordinated)
-- turn. Compares fvWakeModel 0 (wake injection OFF, closed-form polar only)
-- vs 2 (full Biot-Savart injection) under identical body rates/bank, and
-- reports per-wing force, per-wing wake velocity, total roll/yaw moment, and
-- the wake-induced change in each.
module Main (main) where

import Control.Monad (forM_)
import Text.Printf (printf)
import System.Environment (getArgs)
import Data.List (findIndices)

import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Vehicle
  ( addVec, scaleVec, magnitude, zeroVec, airDensity
  , StripState(..), VehicleOutput(..) )
import Born2Flap.Math.Wake ( emptyWake )
import Born2Flap.Math.Firmware
  ( RcChannels(..), FirmwareParams(..), FlightProfile(..), defaultFirmwareParams, defaultRcChannels )
import Born2Flap.Math.Servo ( ServoState(..), servoFromNominal, defaultServoSpec, defaultBatterySpec )
import Born2Flap.Math.Model ( kestrelModel )
import Born2Flap.Math.FirmwareVehicle
  ( FirmwareVehicleState(..), defaultFirmwareVehicleState
  , stepFirmwareVehicleWithMassInertia )
import Born2Flap.Math.Airframe ( airframeInertia )

vx, vy, vz :: Vec3 -> Double
vx (Vec3 a _ _) = a
vy (Vec3 _ b _) = b
vz (Vec3 _ _ c) = c

-- total per-wing aerodynamic force magnitude (lift+drag+pressure)
wingForceMag :: [StripState] -> Double
wingForceMag sts = sum [ magnitude (addVec (addVec (stripLift s) (stripDrag s)) (stripPressure s)) | s <- sts ]

wingWakeMag :: [StripState] -> Double
wingWakeMag sts = sum [ magnitude (stripWakeVelocity s) | s <- sts ]

wingLev :: [StripState] -> Double
wingLev sts = sum [ stripLevStrength s | s <- sts ]

run :: Double -> Double -> Double -> Double -> Int -> Int -> (Double,Double,Double,Double,Double,Double,Double,Double)
run rollYaw bank r throttle wm n =
  let (ix, iy, iz) = airframeInertia kestrelModel 0.050 0.049
      dt = 1/480
      -- body up in body frame after banking about X by 'bank'
      ca = cos bank; sa = sin bank
      bodyUp = Vec3 0 (-sa) ca
      -- coordinated-turn body rates: roll about X is rollYaw, yaw about Z is r
      rates = Vec3 rollYaw 0 r
      flow  = Vec3 6 0 0
      s0 = defaultFirmwareVehicleState
             { fvMassFrame = Just (0.049, iy, iz)
             , fvWakeModel = wm
             , fvWake = emptyWake }
      step (o,s) = stepFirmwareVehicleWithMassInertia 0.050 ix False
                     (defaultRcChannels { rcThrottle = throttle, rcFreq = 1500, rcRudder = 992, rcAileron = 992 })
                     defaultFirmwareParams defaultServoSpec defaultBatterySpec kestrelModel dt
                     flow rates 1000 bodyUp s
      trace = take n (drop 1 (iterate step (VehicleOutput zeroVec zeroVec 0 0 (-1) 0, s0)))
      settled = drop (n `div` 2) trace
      mean f = sum [ f o s | (o,s) <- settled ] / fromIntegral (length settled)
      mL = mean (\o s -> wingForceMag (fvLeftStrips s))
      mR = mean (\o s -> wingForceMag (fvRightStrips s))
      wL = mean (\o s -> wingWakeMag (fvLeftStrips s))
      wR = mean (\o s -> wingWakeMag (fvRightStrips s))
      lL = mean (\o s -> wingLev (fvLeftStrips s))
      lR = mean (\o s -> wingLev (fvRightStrips s))
      rollM = mean (\o s -> vx (totalMomentNm o))
      yawM  = mean (\o s -> vz (totalMomentNm o))
      yawRate = mean (\o s -> vz (fvSolvedBodyRates s))
  in (mL, mR, wL, wR, lL, lR, rollM, yawM)

main :: IO ()
main = do
  args <- getArgs
  if args == ["--stroke"] then strokeAudit else wakeAudit

-- Separate actual shoulder reversals from the oscillator command. Compare
-- complete cycles after settling, with identical speed and angle of attack.
strokeAudit :: IO ()
strokeAudit = do
  putStrLn "bank,half,wing,cycle,lev,Fx_N,Fup_N,Finward_N,tipBend_m,tipTwist_deg"
  forM_ [0,30] $ \bankDeg -> do
    let bank = bankDeg*pi/180
        (ix,iy,iz) = airframeInertia kestrelModel 0.05 0.027
        initial = defaultFirmwareVehicleState {fvMassFrame=Just (0.027,iy,iz)}
        params = defaultFirmwareParams {fwFlapBaseFreqDh=41, fwVerticalMountIncidenceDeg=4,
                   fwProfile=(fwProfile defaultFirmwareParams){profTailElevatorAngleDeg=(-9.7)}}
        step (_,s) = stepFirmwareVehicleWithMassInertia 0.05 ix True
                       defaultRcChannels{rcThrottle=1073,rcFreq=1516} params
                       (servoFromNominal "kestrel" 857 1.332 20) defaultBatterySpec kestrelModel
                       (1/240) (Vec3 (6*cos (pi/45)) 0 (-6*sin (pi/45)))
                       (Vec3 0 0 (if bankDeg==0 then 0 else 0.5)) 30
                       (Vec3 0 (-sin bank) (cos bank)) s
        trace = drop 241 (iterate step (VehicleOutput zeroVec zeroVec 0 0 (-1) 0, initial))
        samples = take 1600 trace
        mean xs = sum xs / fromIntegral (length xs)
        surfaceForce strip = addVec (stripLift strip) (addVec (stripPressure strip) (stripDrag strip))
        force = foldr (addVec . surfaceForce) zeroVec
    forM_ [("L",fvServoLeft,fvLeftStrips),("R",fvServoRight,fvRightStrips)] $ \(wing,servo,strips) -> do
      let speeds = map (servoRateDegPerSec . servo . snd) samples
          bottoms = map (+1) (findIndices id (zipWith (\a b -> a <= 0 && b > 0) speeds (drop 1 speeds)))
          cycles = take 6 (zip bottoms (drop 1 bottoms))
      if length cycles /= 6 then fail "insufficient shoulder reversals" else pure ()
      forM_ (zip [1::Int ..] cycles) $ \(i,(a,b)) -> do
        let cycleFrames = take (b-a) (drop a samples)
            increasing (_,s) = servoRateDegPerSec (servo s) >= 0
            windows = [("down",filter (not . increasing) cycleFrames),
                       ("up",filter increasing cycleFrames),
                       ("before-bottom",take 3 (drop (b-3) samples)),
                       ("after-bottom",take 3 (drop a samples)),
                       ("after-bottom-33ms",take 3 (drop (a+7) samples))]
        if any ((/=0) . outputFlags . fst) cycleFrames then fail "rejected step in stroke audit" else pure ()
        forM_ windows $ \(phase,frames) -> do
          let sections = map (strips . snd) frames
              fs = map force sections
          if null sections then fail "missing half-stroke" else pure ()
          printf "%.0f,%s,%s,%d,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f\n"
            bankDeg (phase::String) (wing::String) i (mean (map (mean . map stripLevStrength) sections))
            (mean (map vx fs)) (mean [vz f*cos bank-vy f*sin bank | f<-fs])
            (mean [vy f*cos bank+vz f*sin bank | f<-fs])
            (mean (map (stripBendM . last) sections)) (mean (map ((*(180/pi)) . stripTwistAero . last) sections))

wakeAudit :: IO ()
wakeAudit = do
  putStrLn "held turn: wake-model 0 (OFF) vs 2 (FULL), bank=30deg, yaw rate=0.5 rad/s"
  putStrLn "wm   Fleft  Fright  wakeL  wakeR  levL  levR  rollM   yawM"
  forM_ [0, 2] $ \wm -> do
    let (mL,mR,wL,wR,lL,lR,rollM,yawM) = run 0.3 (30*pi/180) 0.5 1500 wm 480
    printf "%d  %.5f %.5f %.5f %.5f %.4f %.4f %+.5f %+.5f\n" wm mL mR wL wR lL lR rollM yawM
  putStrLn "side force / yaw authority sweep: yaw rate -0.5..0.5, wake ON"
  forM_ [(-0.5), (-0.25), 0, 0.25, 0.5] $ \r -> do
    let (mL,mR,wL,wR,lL,lR,rollM,yawM) = run 0.3 (30*pi/180) r 1500 2 480
    printf "r=%+.2f  dF=%.5f  dWake=%.5f  dLev=%.4f  rollM=%+.5f  yawM=%+.5f\n"
      r (mL-mR) (wL-wR) (lL-lR) rollM yawM
  -- flat still-air baseline: is there a spurious wake asymmetry?
  putStrLn "still-air baseline (no turn): wake ON vs OFF, per-wing force"
  forM_ [0, 2] $ \wm -> do
    let (mL,mR,wL,wR,lL,lR,rollM,yawM) = run 0 0 0 1500 wm 480
    printf "flap wm=%d  Fleft=%.5f Fright=%.5f wakeL=%.5f wakeR=%.5f rollM=%+.6f\n" wm mL mR wL wR rollM
  putStrLn "GLIDE still-air (throttle=172), per-wing force:"
  forM_ [0, 2] $ \wm -> do
    let (mL,mR,wL,wR,lL,lR,rollM,yawM) = run 0 0 0 172 wm 480
    printf "glide wm=%d  Fleft=%.5f Fright=%.5f wakeL=%.5f wakeR=%.5f rollM=%+.6f\n" wm mL mR wL wR rollM
  printf "airDensity = %.4f kg/m3\n" airDensity