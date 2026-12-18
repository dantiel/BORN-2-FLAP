module Main where
import Control.Monad (unless, forM_)
import Control.Exception (evaluate)
import System.CPUTime (getCPUTime)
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

check label ok=unless ok(fail label)
norm a=sqrt(G.dot a a)
close a b=norm(G.sub a b)<1e-7
-- List-of-lists mat-vec for the FlexibleSpatial [[Double]] matrices.
multiply :: [[Double]] -> [Double] -> [Double]
multiply m v = map (sum . zipWith (*) v) m

main=do
  -- Independent finite differences of the actual moving surface, including
  -- swept/pitched mounts. A normal-only inertia must use these velocities.
  forM_ [wmWing kestrelModel,(wmWing kestrelModel){wsMountAngleDeg=18,wsArmAngleDeg=9,wsServoPitchDeg=7}] $ \wp ->
    forM_ [-1,1] $ \side -> forM_ [-1.2,0,1.2] $ \angle -> do
      let station=wmStations kestrelModel!!11
          make h b t=G.sectionFrame wp station side h 0.08 (0.6*b) (1.2*b) (0.8*t)
          frame=make angle 0.03 0.4
          point f=G.sectionPoint (spanChord station) 0.7 f
          (jh,jb,jt)=G.pointJacobian side (wsRootHeightM wp) 0.6 1.2 0.8 (1.2*0.03) frame(point frame)
          eps=1e-6
          diff a b=G.scale(1/(2*eps))(G.sub (point a)(point b))
      check "hinge geometry Jacobian" (close jh(diff(make(angle+eps)0.03 0.4)(make(angle-eps)0.03 0.4)))
      check "bend geometry Jacobian" (close jb(diff(make angle(0.03+eps)0.4)(make angle(0.03-eps)0.4)))
      check "twist geometry Jacobian" (close jt(diff(make angle 0.03(0.4+eps))(make angle 0.03(0.4-eps))))
      check "orthonormal section" (abs(G.dot(G.sfChord frame)(G.sfNormal frame))<1e-12 && abs(norm(G.sfNormal frame)-1)<1e-12)
  let model=kestrelModel; wp=wmWing model; table=wmElastic model
      inertia=airframeInertia model 0.05 0.049
      input=VehicleInput (1/480) (Vec3 6 0 0) zeroVec 0 0 0 0 1000 (Vec3 0 0 1)
  forM_ [-1.2,0,1.2] $ \angle -> forM_ [0,0.3,1.1] $ \twist -> do
    let states=[emptyStrip {stripBendM=0.02*b,stripBendSlope=0.02*s,stripTwistAero=twist*t}
               |(b,s,t)<-zip3(etBendShape table)(etSlopeShape table)(etTwistShape table)]
        rs=wingLoadsWithStroke True 1 angle 0 0 input model 0.08 states
        direct=sum[airDensity*pi*c*c*etDr table/8*(G.dot normal j)^2
                   |(station,r)<-zip(wmStations model)rs,k<-[-1,1]
                   ,let c=spanChord station
                        (pos,chord,_,normal,_,_)=resultFrame r
                        point=G.add pos(G.scale(-c/4+k*c/sqrt 32)chord)
                        j=G.cross(Vec3 1 0 0)(G.sub point(Vec3 0 0(wsRootHeightM wp)))]
        (dry,wet)=flexibleMasses model 0.05 0.049 inertia airDensity 0.08 ((angle,0.02,twist),(angle,0.02,twist))
        actual=wet!!7!!7-dry!!7!!7
        quadratic v=sum(zipWith (*) v(multiply wet v))
    let unitFrame r =
          let (_,chord,spanDir,normal,_,_) = resultFrame r
              axes = [chord,spanDir,normal]
          in all (\v -> abs (norm v - 1) < 1e-12) axes &&
             all ((<1e-12).abs) [G.dot chord spanDir,G.dot chord normal,G.dot spanDir normal]
    check "bent strip has orthonormal aerodynamic axes" (all unitFrame rs)
    check ("deformed fluid quadrature "++show(angle,twist,actual,direct)) (abs(actual-direct)<1e-12)
    check "symmetric coupled mass" (and[abs(wet!!i!!j-wet!!j!!i)<1e-12|i<-[0..11],j<-[0..11]])
    check "positive kinetic energy" (and[quadratic[sin(fromIntegral(i*k)+0.4)|i<-[1..12::Int]]>0|k<-[1..24::Int]])
  let section g=WakeSection (Vec3 (-0.15) 0 0) (Vec3 0 1 0) (Vec3 1 0 0) 0.4 0.2 g
      seeded=advanceWake (1/60) zeroVec zeroVec 0.55 zeroVec zeroVec zeroVec zeroVec [section 0.5] [] emptyWake
      query=Vec3 0 0 0
      flow=wakeVelocity seeded query
      held=iterate(advanceWake (1/60) zeroVec zeroVec 0.55 zeroVec zeroVec zeroVec zeroVec [section 0.5] [])seeded!!20
      escaped=iterate(advanceWake (1/60)(Vec3 15 0 0)zeroVec 0.55 zeroVec zeroVec zeroVec zeroVec [section 0.5] [])seeded!!60
      turn=G.rotateAxis 0.8 (Vec3 1 0 0)
  check "starting vortex opposes positive circulation startup" (vz flow<0)
  check "wake survives a stopped/reversing wing" (norm(wakeVelocity held query)>0.01)
  check "steady circulation is not emitted repeatedly" (length(wakeVortices held)==1)
  check "wake convects away in the air frame" (null(wakeVortices escaped))
  check "wake basis rotation" (close (turn flow)(wakeVelocity(rotateWake turn seeded)(turn query)))
  check "finite core at reversal crossing" (all (\v->not(isNaN(norm v)||isInfinite(norm v)))
       [wakeVelocity seeded p|v<-wakeVortices seeded,p<-vortexCorners v])
  -- Per-wing wake drift: vortices are tagged by side and convect with that
  -- wing's own wind delta (local wind minus body-origin wind). An asymmetric
  -- gust therefore trails the two wings' wakes differently: the tailwinded
  -- wing recedes less than the headwinded one, and the ordering mirrors when
  -- the wind is flipped.
  let ls g = WakeSection (Vec3 (-0.15) 0 0) (Vec3 0 1 0) (Vec3 1 0 0) 0.4 0.2 g
      meanX vs = case vs of
        [] -> 0
        _  -> sum [a | v <- vs, Vec3 a _ _ <- vortexCorners v] / fromIntegral (4 * length vs)
      sideLoops side w = filter (\v -> vortexSide v == side && vortexClosed v) (wakeVortices w)
      tailwind = advanceWake (1/60) (Vec3 5 0 0) zeroVec 0.55 (Vec3 2 0 0) (Vec3 (-2) 0 0) zeroVec zeroVec [ls 0.5] [ls 0.5] emptyWake
      headwind = advanceWake (1/60) (Vec3 5 0 0) zeroVec 0.55 (Vec3 (-2) 0 0) (Vec3 2 0 0) zeroVec zeroVec [ls 0.5] [ls 0.5] emptyWake
  check "per-wing drift tags left and right loops" (length (sideLoops (-1) tailwind) == 1 && length (sideLoops 1 tailwind) == 1)
  check "tailwinded wing's wake recedes less" (meanX (sideLoops (-1) tailwind) > meanX (sideLoops 1 tailwind))
  check "per-wing drift mirrors with the wind" (meanX (sideLoops (-1) headwind) < meanX (sideLoops 1 headwind))
  -- Far-field cutoff: a closed loop is a dipole (~1/r^3), so beyond
  -- farFieldCutoff*radius its contribution sits below the core/age noise
  -- floor. Verify the optimized wakeVelocity matches an exact per-vortex
  -- Biot-Savart sum within a tight relative tolerance, and that a loop well
  -- past the cutoff is dropped while one just inside it is kept.
  let ring g c p = Vortex [addVec p (Vec3 (-c) (-c) 0), addVec p (Vec3 c (-c) 0)
                          ,addVec p (Vec3 c c 0), addVec p (Vec3 (-c) c 0)] g (0.05*c) 0 0 True
      -- A realistic near cluster (shed circulation ~0.15-0.25): every loop sits
      -- within the cutoff of every probe, so all are evaluated exactly. Only the
      -- far loop is dropped, so the residual error is its dipole tail (<1e-3 m/s).
      near = [ ring 0.25 0.06 (Vec3 0 0 0)
             , ring (-0.18) 0.05 (Vec3 0.3 0.1 0)
             , ring 0.15 0.05 (Vec3 (-0.25) (-0.1) 0) ]
      farLoop = ring 2.0 0.1 (Vec3 12 0 0)
      loops = near ++ [farLoop]
      cutoffWake = Wake loops [] 0 defaultWakeShedHz defaultWakeLifespan
      exact p = foldl addVec (Vec3 0 0 0) [ vortexVelocity v p | v <- loops ]
      probes = [ Vec3 0.05 0.05 0, Vec3 0.2 0.15 0, Vec3 (-0.1) (-0.05) 0
               , Vec3 0.1 0 0.05, Vec3 0 (-0.05) 0.02 ]
      cutoffErr p = norm (G.sub (wakeVelocity cutoffWake p) (exact p))
  check "far-field cutoff matches exact Biot-Savart" (maximum (map cutoffErr probes) < 1e-3)
  check "far loop beyond cutoff is dropped" (norm (wakeVelocity (Wake [farLoop] [] 0 defaultWakeShedHz defaultWakeLifespan) (Vec3 0 0 0)) < 1e-12)
  check "near loop inside cutoff is kept" (norm (wakeVelocity (Wake [ring 0.25 0.06 (Vec3 0 0 0)] [] 0 defaultWakeShedHz defaultWakeLifespan) (Vec3 0.1 0.1 0)) > 1e-6)
  -- Wake air must alter the actual strip solver, with identical treatment in
  -- glide and flap. Uniform air/body offsets preserve Galilean invariance.
  let at v ss=wingLoadsWithStroke True 1 0.2 (-2) (-2) input{bodyVelocityMS=v} model 0.08 ss
      base=at(Vec3 6 0 0)initialStrips
      moved=at(Vec3 7 0 2)[s{stripWindDelta=Vec3 1 0 2}|s<-initialStrips]
      disturbed=at(Vec3 6 0 0)[s{stripWakeVelocity=flow}|s<-initialStrips]
  check "Galilean/local-airflow invariance" (and(zipWith(\a b->close(resultForce a)(resultForce b))base moved))
  check "wake enters aerodynamic force path" (sum[ norm(G.sub(resultForce a)(resultForce b))|(a,b)<-zip base disturbed]>0.01)
  start<-getCPUTime
  evaluate $ sum [let (m,b,g)=flexibleSpatialSystem model 0.05 0.049 inertia airDensity 0.08
                       ((fromIntegral i/1000,0.02,0.2),(-0.2,0.01,-0.1))
                       [6,0,0,0.1,0.2,0.1,4,3,0.1,0.3,0.2,0.1] (Vec3 0 0 (-9.81))
                 in sum(concat m)+sum b+sum g|i<-[1..480::Int]]
  matrixEnd<-getCPUTime
  printf "Inertia assembly + bias: %.3f ms/step\n" (fromIntegral(matrixEnd-start)/1e9/480::Double)
  fullStart<-getCPUTime
  let (ix,iy,iz)=inertia
      run yaw=take 480(tail(iterate (\(_,s)->stepFirmwareVehicleWithMassInertia 0.05 ix False
                  defaultRcChannels{rcThrottle=0.8,rcRudder=yaw,rcFreq=0.5} defaultFirmwareParams
                  defaultServoSpec defaultBatterySpec model (1/480) (Vec3 6 0 0) zeroVec 1000 (Vec3 0 0 1) s)
                  (VehicleOutput zeroVec zeroVec 0 0 (-1) 0,defaultFirmwareVehicleState{fvMassFrame=Just(0.049,iy,iz)})))
      sample=run 0.4
  check "coupled flapping with live wake converges" (all((==0).outputFlags.fst)sample)
  let glideStep (_,s) = stepFirmwareVehicleWithMassInertia 0.05 ix False defaultRcChannels
            defaultFirmwareParams defaultServoSpec defaultBatterySpec model (1/480)
            (Vec3 8 0 (-1)) zeroVec 1000 (Vec3 0 0 1) s
      glide = snd (iterate glideStep (VehicleOutput zeroVec zeroVec 0 0 (-1) 0,
                     defaultFirmwareVehicleState {fvMassFrame=Just(0,iy,iz)}) !! 240)
      tips = filter (not . vortexClosed) (reverse (wakeVortices (fvWake glide)))
      newest side = take 1 (filter ((==side) . vortexSide) tips)
      pair = newest (-1) ++ newest 1
      points = concatMap vortexCorners pair
      mid = G.scale (1 / fromIntegral (length points)) (foldr G.add zeroVec points)
  check ("positive-lift tip vortices induce downwash between the wings " ++
         show (map vortexGamma pair, map (z . stripLift) (fvRightStrips glide),
               wakeVelocity ((fvWake glide){wakeVortices=pair}) mid))
    (length pair == 2 && sum (map (z . stripLift) (fvLeftStrips glide ++ fvRightStrips glide)) > 0 &&
     z (wakeVelocity ((fvWake glide){wakeVortices=pair}) mid) < 0)
  check "roll impulse closes with elastic inertia" (all(\(_,s)->case fvRollBalance s of
       [a,g,b,p,h,e,_,_]->abs(a+g-b-p-h-e)<1e-6; _->False)sample)
  end<-getCPUTime
  printf "PASS wake/reversal, deformed inertia, geometry, local airflow, coupled impulse; %.3f ms/step\n"
    (fromIntegral(end-fullStart)/1e9/480::Double)
  printf "Live vortex loops: %d\n" (length(wakeVortices(fvWake(snd(last sample)))))

  -- ── Turning-stroke validation (slow, deep; both directions) ─────────────
  -- Shielding must EMERGE from the wake geometry — no fixed inside-wing
  -- penalty, no bank-angle boost. A symmetric stroke sheds a mirror-symmetric
  -- wake (vanishing left/right field asymmetry at mirror probes); a turn sheds
  -- an asymmetric wake whose asymmetry flips with turn direction. Record
  -- per-wing airflow, downstroke force, hinge torque, motor power and roll.
  let mirror (Vec3 a b c) = Vec3 a (-b) c
      flap rc = take 240 (drop 1 (iterate (\ (_,s) -> stepFirmwareVehicleWithMassInertia 0.05 ix False
                    rc defaultFirmwareParams defaultServoSpec defaultBatterySpec model (1/480)
                    (Vec3 6 0 0) zeroVec 1000 (Vec3 0 0 1) s)
                    (VehicleOutput zeroVec zeroVec 0 0 (-1) 0, defaultFirmwareVehicleState { fvMassFrame = Just (0.049,iy,iz) })))
      straight = flap defaultRcChannels { rcThrottle = 1500, rcFreq = 1500 }
      rightTurn = flap defaultRcChannels { rcThrottle = 1500, rcFreq = 1500, rcAileron = 1811 }
      leftTurn  = flap defaultRcChannels { rcThrottle = 1500, rcFreq = 1500, rcAileron = 172 }
      -- Fixed mirror probe pairs from the (symmetric) straight-flight strips,
      -- so the wake field itself is sampled at the same symmetric points for
      -- every run — isolating field asymmetry from flap-position asymmetry.
      probes = zip (map stripPosition (fvLeftStrips (snd (last straight))))
                   (map stripPosition (fvRightStrips (snd (last straight))))
      fieldAsym w = sum [ magnitude (addVec (wakeVelocity w l) (scaleVec (-1) (mirror (wakeVelocity w r))))
                        | (l, r) <- probes ]
      converged run = all ((== 0) . outputFlags . fst) run
      settled run = drop 120 run
      mean f xs = sum (map f xs) / fromIntegral (length xs)
      rollMean run    = mean (x . fvSolvedBodyRates . snd) (settled run)
      hingeAsym run   = mean (\ (_,s) -> fvLeftHingeTorqueNm s - fvRightHingeTorqueNm s) (settled run)
      forceAsym run   = mean (\ (_,s) -> sum (fvLeftStripForceMag s) - sum (fvRightStripForceMag s)) (settled run)
      powerMean run   = mean (totalMechanicalPowerW . fst) (settled run)
      airAsym run     = mean (\ (_,s) -> mean magnitude (map stripAirVelocity (fvLeftStrips s))
                                       - mean magnitude (map stripAirVelocity (fvRightStrips s))) (settled run)
      wakeAsym run    = fieldAsym (fvWake (snd (last run)))
      row name run = printf "%s  roll=% .3f  hingeAsym=% .4f  forceAsym=% .4f  power=% .2f  airAsym=% .3f  wakeAsym=% .4f  conv=%s\n"
                      name (rollMean run) (hingeAsym run) (forceAsym run) (powerMean run) (airAsym run) (wakeAsym run) (show (converged run))
  printf "turning-stroke validation (deep throttle=1500, neutral freq):\n"
  row "straight" straight
  row "right   " rightTurn
  row "left    " leftTurn
  let turnRollMag = max (abs (rollMean rightTurn)) (abs (rollMean leftTurn))
      turnHingeMag = max (abs (hingeAsym rightTurn)) (abs (hingeAsym leftTurn))
      turnWakeMag = max (wakeAsym rightTurn) (wakeAsym leftTurn)
  check "turning strokes converge in both directions" (converged straight && converged rightTurn && converged leftTurn)
  check "straight stroke is laterally balanced" (abs (rollMean straight) < 0.5 * turnRollMag
                                                   && abs (hingeAsym straight) < 0.5 * turnHingeMag)
  check "downstroke roll is physically supported" (signum (rollMean rightTurn) /= 0
                                                   && signum (rollMean rightTurn) == - signum (rollMean leftTurn))
  check "hinge-load asymmetry flips with turn direction" (signum (hingeAsym rightTurn) == - signum (hingeAsym leftTurn))
  check "wake field is mirror-symmetric in straight flight" (wakeAsym straight < 0.3 * turnWakeMag)
  check "wake shielding emerges from turn geometry" (wakeAsym rightTurn > 1e-6 && wakeAsym leftTurn > 1e-6)

  -- Per-strip wind: an asymmetric wind delta (one wing in stronger local air)
  -- must tilt the downstroke force and roll, and flip sign when mirrored. The
  -- delta persists across steps (stripWindDelta is state, never re-derived),
  -- so injecting it once matches b2f_math_set_strip_wind semantics.
  let setStripWind left right = defaultFirmwareVehicleState
            { fvMassFrame = Just (0.049, iy, iz)
            , fvLeftStrips  = [ s { stripWindDelta = left  } | s <- initialStrips ]
            , fvRightStrips = [ s { stripWindDelta = right } | s <- initialStrips ] }
      flapWind st = take 240 (drop 1 (iterate (\ (_,s) -> stepFirmwareVehicleWithMassInertia 0.05 ix False
                    defaultRcChannels { rcThrottle = 1500, rcFreq = 1500 } defaultFirmwareParams
                    defaultServoSpec defaultBatterySpec model (1/480)
                    (Vec3 6 0 0) zeroVec 1000 (Vec3 0 0 1) s)
                    (VehicleOutput zeroVec zeroVec 0 0 (-1) 0, st)))
      windLeft  = flapWind (setStripWind (Vec3 (-2) 0 0) zeroVec)
      windRight = flapWind (setStripWind zeroVec (Vec3 (-2) 0 0))
  check "per-strip wind converges" (converged windLeft && converged windRight)
  check "per-strip wind shifts downstroke force" (abs (forceAsym windLeft - forceAsym windRight) > 1e-3)
  check "wind-driven force asymmetry flips with side" (signum (forceAsym windLeft) == - signum (forceAsym windRight))
  check "wind-driven roll flips with side" (signum (rollMean windLeft) == - signum (rollMean windRight))

  -- ── Banked-turn / sideslip roll (the banking moment) ────────────────────
  -- A bird banks by sideslipping: the lateral airspeed component resolves
  -- through the two wings' dihedral-tilted normals, loading the outside wing
  -- and unloading the inside one. This dihedral response is the dominant,
  -- physically-supported banking moment (order 0.1 rad/s per m/s of sideslip)
  -- and must flip sign with the sideslip direction. The free wake, by
  -- contrast, is mirror-symmetric in steady flight: its induced velocity is
  -- the far-field downwash (~0.03 m/s, correct) and adds ~zero roll — never a
  -- fixed inside-wing penalty. Verify BOTH channels.
  let flapSlip :: Bool -> Vec3 -> [(VehicleOutput, FirmwareVehicleState)]
      flapSlip useWake vel = take 300 (drop 1 (iterate (\ (_,s) -> stepFirmwareVehicleWithMassInertia 0.05 ix False
                    defaultRcChannels { rcThrottle = 1500, rcFreq = 1500 } defaultFirmwareParams
                    defaultServoSpec defaultBatterySpec model (1/480)
                    vel zeroVec 1000 (Vec3 0 0 1) s)
                    (VehicleOutput zeroVec zeroVec 0 0 (-1) 0,
                     (if useWake then baseSlip else baseSlip { fvWakeModel = 0 }))))
      baseSlip = defaultFirmwareVehicleState { fvMassFrame = Just (0.049, iy, iz) }
      settledSlip = drop 200
      rollSlip run = sum [ x (fvSolvedBodyRates (snd st)) | st <- settledSlip run ]
                       / fromIntegral (length (settledSlip run))
      slipR = flapSlip True (Vec3 6 1 0)
      slipL = flapSlip True (Vec3 6 (-1) 0)
      slipRNoWake = flapSlip False (Vec3 6 1 0)
      slipLNoWake = flapSlip False (Vec3 6 (-1) 0)
  printf "Sideslip roll step, wake on (R,L) = (%.5f,%.5f), off = (%.5f,%.5f) rad/s\n"
    (rollSlip slipR) (rollSlip slipL) (rollSlip slipRNoWake) (rollSlip slipLNoWake)
  check "banked turn: sideslip drives a strong dihedral roll" (abs (rollSlip slipR) > 0.05)
  check "banked turn: dihedral roll flips with sideslip" (signum (rollSlip slipR) == - signum (rollSlip slipL))
  check "banked turn: wake adds no spurious roll" (abs (rollSlip slipR - rollSlip slipRNoWake) < 0.005)
  check "banked turn: wake-off roll matches wake-on both directions"
        (abs (rollSlip slipR - rollSlip slipRNoWake) < 0.005 && abs (rollSlip slipL - rollSlip slipLNoWake) < 0.005)
