-- Coupled dry structure and normal added-air inertia on the SAME deformed
-- sections as the aerodynamic solver. Coordinates: CG translation, body
-- rotation, L/R hinges, L bend/twist, R bend/twist. Fluid has no weight.
module Born2Flap.Math.FlexibleSpatial
  ( flexibleSpatialSystem, flexibleMasses ) where

import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Model (WingModel(..))
import Born2Flap.Math.Planform
import Born2Flap.Math.Structure (WingElasticTable(..))
import Born2Flap.Math.Servo (reflectedDriveInertia)
import qualified Born2Flap.Math.WingGeometry as G
import Control.Monad (forM_)
import Data.Array.ST (runSTUArray, newArray, readArray, writeArray)
import Data.Array.Unboxed ((!))

type Matrix = [[Double]]
type Pose = (Double,Double,Double)

radians :: Double -> Double
radians degrees = degrees * pi / 180

addM, subM :: Matrix -> Matrix -> Matrix
addM=zipWith(zipWith (+))
subM=zipWith(zipWith (-))
-- Local list-of-lists mat-vec (this experimental module keeps [[Double]]).
multiply :: Matrix -> [Double] -> [Double]
multiply m v = map (sum . zipWith (*) v) m
diag :: [Double] -> Matrix
diag ds=[[if i==j then d else 0|j<-[0..11::Int]]|(i,d)<-zip [0..] ds]
xyz :: Vec3 -> [Double]
xyz (Vec3 x y z)=[x,y,z]
vec :: [Double] -> Vec3
vec [x,y,z]=Vec3 x y z
vec _=error "spatial vector dimension"

-- Chord quadrature integrates both the uniform dry sheet and the plate's
-- normal added mass exactly (including c^2/32 pitching variance). The section
-- geometry mirrors stepStripPreparedMotion (Vehicle.hs): the flap hinge is the
-- body X axis yawed/pitched by the mount angles, dihedral+bend-slope rotate the
-- rest frame about X, and the leading edge follows one rigid rotation plus the
-- elastic bend offset. This keeps the fluid-inertia quadrature on the SAME
-- deformed sections as the live aerodynamic solver.
wingPoints :: WingModel -> Double -> Double -> Double -> Pose
           -> [(Double,Double,Vec3,[Vec3])]
wingPoints model cg incidence side (stroke,bend,twist) =
  let wp=wmWing model; tab=wmElastic model; stations=wmStations model
      area=sum(map spanChord stations); dr=etDr tab
      spanM=wsSpanM wp
      rootHeight=wsRootHeightM wp
      mountRad=radians(wsMountAngleDeg wp)
      servoPitchRad=radians(wsServoPitchDeg wp)
      armRad=radians(wsArmAngleDeg wp)
      wingPitchRad=radians(wsWingPitchDeg wp)
      hingeAxis=Vec3 (cos mountRad*cos servoPitchRad) (side*sin mountRad*cos servoPitchRad) (sin servoPitchRad)
      u=side*stroke
      sweep0=mountRad+armRad
      mountPitchRad=servoPitchRad+wingPitchRad
      geometry station b s t =
        let fraction=spanFraction station
            chord=spanChord station
            bendSlope=s*bend
            sweepTotal=sweep0+spanSweep station
            dihedralBase=spanDihed station+atan bendSlope
            dihedralApprox=stroke*cos mountRad*cos servoPitchRad+spanDihed station
            chordS=Vec3 (cos sweepTotal) (side*sin sweepTotal) 0
            spanS=G.rotateX (side*dihedralBase) (Vec3 (-sin sweepTotal) (side*cos sweepTotal) 0)
            normalS=G.rotateX (side*dihedralBase) (Vec3 0 0 1)
            chordBase=G.rotateAxis u hingeAxis chordS
            spanBase=G.rotateAxis u hingeAxis spanS
            normalBase=G.rotateAxis u hingeAxis normalS
            ci=cos (incidence+spanTwist station+t*twist+mountPitchRad)
            si=sin (incidence+spanTwist station+t*twist+mountPitchRad)
            chordAxis=G.add (G.scale ci chordBase) (G.scale si normalBase)
            normal=G.add (G.scale ci normalBase) (G.scale (-si) chordBase)
            spanAxis=spanBase
            spanRest0=G.rotateX (side*spanDihed station) (Vec3 (-sin sweep0) (side*cos sweep0) 0)
            leadingEdge=G.add (Vec3 (wsMountX wp) 0 rootHeight)
              (G.add (G.rotateAxis u hingeAxis
                        (G.add (G.scale (-spanLeadX station) (Vec3 1 0 0))
                               (G.scale (wsShoulderM wp+spanM*fraction) spanRest0)))
                     (G.scale (b*bend) (G.rotateX (side*dihedralApprox) (Vec3 0 0 1))))
            bendAxisN=G.rotateAxis u hingeAxis (Vec3 side 0 0)
        in (chord,chordAxis,normal,spanAxis,leadingEdge,bendAxisN,dihedralApprox)
      columns (_,chordAxis,_,spanAxis,leadingEdge,bendAxisN,dihedralApprox) pos b s t =
        let rel=G.sub pos(Vec3 cg 0 0)
            jh=G.scale side (G.cross hingeAxis (G.sub pos (Vec3 0 0 rootHeight)))
            offset=G.sub pos leadingEdge
            slope=s*bend
            jb=G.add (G.scale b (G.rotateX (side*dihedralApprox) (Vec3 0 0 1)))
                     (G.scale (s/(1+slope*slope)) (G.cross bendAxisN offset))
            jt=G.scale (-side*t) (G.cross spanAxis offset)
            body=[Vec3 1 0 0,Vec3 0 1 0,Vec3 0 0 1]
              ++ map (`G.cross` rel) [Vec3 1 0 0,Vec3 0 1 0,Vec3 0 0 1]
        in body ++ [jh,jb,jt]
  in [(dry,fluid,normal,columns geo pos b s t)
     | (station,(b,s,t))<-zip stations(zip3(etBendShape tab)(etSlopeShape tab)(etTwistShape tab))
     , let geo@(chord,chordAxis,normal,_,leadingEdge,_,_)=geometry station b s t
     , isFluid<-[False,True], k<-[-1,1]
     , let pos=G.sub leadingEdge (G.scale ((0.5+k/if isFluid then sqrt 32 else sqrt 12)*chord) chordAxis)
           dry=if isFluid then 0 else referenceWingMassKg*chord/area/2
           fluid=if isFluid then pi*chord*chord*dr/8 else 0]

wingMass :: WingModel -> Double -> Double -> Double -> Double -> Pose -> (Matrix,Matrix)
wingMass model cg incidence density side pose =
  let indices=[0..5]++if side<0 then [6,8,9] else [7,10,11]
      entries=runSTUArray $ do
        a<-newArray (0,287) 0
        forM_ (wingPoints model cg incidence side pose) $ \(dry,fluid,n,js)->do
          let columns=zip3 indices js(map(G.dot n)js)
          forM_ columns $ \(i,ji,ni)->forM_ columns $ \(j,jj,nj)->
            if i>j then pure () else do
              let k=i*12+j; d=dry*G.dot ji jj; f=density*fluid*ni*nj
              previousDry<-readArray a k
              previousWet<-readArray a (144+k)
              writeArray a k $! previousDry+d
              writeArray a (144+k) $! previousWet+d+f
        pure a
      matrix offset=[[entries!(offset+min i j*12+max i j)|j<-[0..11]]|i<-[0..11]]
  in (matrix 0,matrix 144)

flexibleMasses :: WingModel -> Double -> Double -> (Double,Double,Double)
               -> Double -> Double -> (Pose,Pose) -> (Matrix,Matrix)
flexibleMasses model mass cg (ix,iy,iz) density incidence (left,right) =
  let (flatL,_)=wingMass model cg 0 0 (-1) (0,0,0)
      (flatR,_)=wingMass model cg 0 0 1 (0,0,0)
      flat=addM flatL flatR
      locked=[[if i<6&&j<6 then v else 0|(j,v)<-zip[0::Int ..]row]|(i,row)<-zip[0::Int ..]flat]
      base=subM (diag [mass,mass,mass,ix,iy,iz,reflectedDriveInertia,reflectedDriveInertia,0,0,0,0]) locked
      (dl,ml)=wingMass model cg incidence density (-1) left
      (dr,mr)=wingMass model cg incidence density 1 right
  in (addM base(addM dl dr),addM base(addM ml mr))

-- Contract mass derivatives before assembling bias. Only geometry is
-- differenced, never forces or time history; the Newton solve reuses this
-- frame's matrix and bias. The energy gradient includes all elastic DOFs.
flexibleSpatialSystem :: WingModel -> Double -> Double -> (Double,Double,Double)
                      -> Double -> Double -> (Pose,Pose) -> [Double] -> Vec3
                      -> (Matrix,[Double],[Double])
flexibleSpatialSystem model mass cg inertia density incidence poses@(left,right) velocity gravity =
  let (dry,m)=flexibleMasses model mass cg inertia density incidence poses
      eps=1e-5
      posePlus (h,b,t) [dh,db,dt] a=(h+a*dh,b+a*db,t+a*dt)
      posePlus _ _ _=error "wing pose dimension"
      contract side pose indices =
        let rates=map(velocity!!) indices
            localVelocity=take 6 velocity++rates
            points q=wingPoints model cg incidence side q
            momentum ps=foldl' (zipWith (+)) (replicate 9 0)
              [let v=foldl' G.add (Vec3 0 0 0)(zipWith G.scale localVelocity js)
                   force=G.add (G.scale d v)(G.scale(density*f*G.dot n v)n)
               in map (`G.dot` force) js |(d,f,n,js)<-ps]
            energy ps=sum
              [let v=foldl' G.add (Vec3 0 0 0)(zipWith G.scale localVelocity js)
                   normalSpeed=G.dot n v
               in 0.5*(d*G.dot v v+density*f*normalSpeed*normalSpeed) |(d,f,n,js)<-ps]
            directional=zipWith (\a b->(a-b)/(2*eps))
              (momentum(points(posePlus pose rates eps))) (momentum(points(posePlus pose rates (-eps))))
            gradient=[(energy(points(posePlus pose axis eps))-energy(points(posePlus pose axis (-eps))))/(2*eps)
                     |axis<-[[1,0,0],[0,1,0],[0,0,1]]]
            localBias=zipWith (-) directional(replicate 6 0++gradient)
        in [sum[g|(j,g)<-zip ([0..5]++indices) localBias,j==i]|i<-[0..11]]
      shapeBias=zipWith (+)(contract (-1) left [6,8,9])(contract 1 right [7,10,11])
      momentum=multiply m velocity
      v=vec(take 3 velocity); omega=vec(take 3(drop 3 velocity))
      p=vec(take 3 momentum); angular=vec(take 3(drop 3 momentum))
      coadjoint=xyz(G.cross omega p)++xyz(G.add(G.cross omega angular)(G.cross v p))++replicate 6 0
      fluidP=vec(take 3(multiply(subM m dry)velocity))
      -- The steady section polar already accounts for the Kutta/Munk couple.
      overlap=replicate 3 0++xyz(G.cross v fluidP)++replicate 6 0
      basis=multiply m (xyz(G.cross omega v)++replicate 9 0)
      bias=zipWith (-)(zipWith (+)shapeBias coadjoint)(zipWith (+)overlap basis)
  in (m,bias,multiply dry(xyz gravity++replicate 9 0))