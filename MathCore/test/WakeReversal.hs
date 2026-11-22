module Main where
import Control.Monad (unless, forM_)
import Control.Exception (evaluate)
import System.CPUTime (getCPUTime)
import Text.Printf (printf)
import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Wake
import qualified Born2Flap.Math.WingGeometry as G
import Born2Flap.Math.FlexibleSpatial
import Born2Flap.Math.SpatialDynamics (multiply)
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
    check ("deformed fluid quadrature "++show(angle,twist,actual,direct)) (abs(actual-direct)<1e-12)
    check "symmetric coupled mass" (and[abs(wet!!i!!j-wet!!j!!i)<1e-12|i<-[0..11],j<-[0..11]])
    check "positive kinetic energy" (and[quadratic[sin(fromIntegral(i*k)+0.4)|i<-[1..12::Int]]>0|k<-[1..24::Int]])
  let section g=WakeSection (Vec3 (-0.15) 0 0) (Vec3 0 1 0) (Vec3 1 0 0) 0.4 0.2 g
      seeded=advanceWake (1/120) zeroVec zeroVec 0.55 [section 0.5] emptyWake
      query=Vec3 0 0 0
      flow=wakeVelocity seeded query
      held=iterate(advanceWake (1/120) zeroVec zeroVec 0.55 [section 0.5])seeded!!20
      escaped=iterate(advanceWake (1/120)(Vec3 15 0 0)zeroVec 0.55 [section 0.5])seeded!!60
      turn=G.rotateAxis 0.8 (Vec3 1 0 0)
  check "starting vortex opposes positive circulation startup" (vz flow<0)
  check "wake survives a stopped/reversing wing" (norm(wakeVelocity held query)>0.01)
  check "steady circulation is not emitted repeatedly" (length(wakeVortices held)==1)
  check "wake convects away in the air frame" (null(wakeVortices escaped))
  check "wake basis rotation" (close (turn flow)(wakeVelocity(rotateWake turn seeded)(turn query)))
  check "finite core at reversal crossing" (all (\v->not(isNaN(norm v)||isInfinite(norm v)))
       [wakeVelocity seeded p|v<-wakeVortices seeded,p<-vortexCorners v])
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
  check "roll impulse closes with elastic inertia" (all(\(_,s)->case fvRollBalance s of
       [a,g,b,p,h,e,_,_]->abs(a+g-b-p-h-e)<1e-6; _->False)sample)
  end<-getCPUTime
  printf "PASS wake/reversal, deformed inertia, geometry, local airflow, coupled impulse; %.3f ms/step\n"
    (fromIntegral(end-fullStart)/1e9/480::Double)
  printf "Live vortex loops: %d\n" (length(wakeVortices(fvWake(snd(last sample)))))
