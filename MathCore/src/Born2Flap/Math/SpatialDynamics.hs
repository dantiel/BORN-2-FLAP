-- Rigid fuselage + two articulated wings. Generalized velocity order is
-- [vCG.x,vCG.y,vCG.z,omega.x,omega.y,omega.z,leftRate,rightRate].
-- Added fluid carries inertia, not weight. Normal-only fluid inertia is
-- assembled at its chordwise distribution, including its pitching moment.
module Born2Flap.Math.SpatialDynamics (spatialSystem, tailFluidInertia, rolledTailFluidInertia, splitTailFluidInertia, multiply) where

import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Model (WingModel(..))
import Born2Flap.Math.Planform
import Born2Flap.Math.Servo (reflectedDriveInertia)
import Born2Flap.Math.Airframe (tailRootX, tailOutline)
import Born2Flap.Math.Matrix
  ( Mat(..), matFromRows, matIndex, matZero, matDiagonal, matOuter
  , matAdd, matSub, matScale, matMulVec )
import Data.List (sort, foldl')
import Data.IORef (IORef, newIORef, readIORef, atomicModifyIORef')
import System.IO.Unsafe (unsafePerformIO)
import System.Mem.StableName (StableName, makeStableName)

-- | Matrix-vector product under the historical name used by the firmware
-- solver. Operates on the flat unboxed 'Mat' (no list-of-lists traversal).
multiply :: Mat -> [Double] -> [Double]
multiply = matMulVec
{-# INLINE multiply #-}

cross :: [Double] -> [Double] -> [Double]
{-# INLINE cross #-}
cross [a,b,c] [d,e,f] = [b*f-c*e,c*d-a*f,a*e-b*d]
cross _ _ = error "spatial vector dimension"

-- Gram matrix G_ij = (cov . row_i) . row_j, 8x8, from a 3x3 covariance and a
-- list of 8 row vectors (each a 3-vector). Bit-identical to the previous
-- list-of-lists formulation; the result is a flat unboxed matrix.
gram :: Mat -> [[Double]] -> Mat
gram cov rows = matFromRows
  [ [ sum (zipWith (*) weighted r2) | r2 <- rows ]
  | row <- rows, let weighted = multiply cov row ]

-- d/dt of the Gram matrix when the row vectors depend on the generalized
-- coordinates: product(a,b)_ij = (cov . a_i) . b_j.
derivative :: Mat -> [[Double]] -> [[Double]] -> Mat
derivative cov rows rates =
  let product a b = matFromRows
        [ [ sum (zipWith (*) (multiply cov row) r2) | r2 <- b ]
        | row <- a ]
  in matAdd (product rates rows) (product rows rates)

-- Host locked tensor is the dry, flat-wing tensor about the configured CG.
-- Subtract the same flat wing quadrature before adding its moving geometry;
-- this keeps both the total dry mass and the configured flat-wing CG exact.
--
-- The covariance matrices, the dry flat-wing block and the resulting base mass
-- matrix are pure functions of the (constant) model, mass, CG and inertia. They
-- were rebuilt every physics step; 'SpatialPrecomp' hoists that build out of
-- the hot path so it runs once per bird instead of once per step.

-- | Constant-per-bird spatial data: dry/fluid covariance (3×3), the wing root
-- height, and the 8×8 base mass matrix (host inertia diagonal minus the dry
-- flat-wing body-only block). None of it changes between physics steps.
data SpatialPrecomp = SpatialPrecomp
  { spBase     :: !Mat    -- ^ 8×8 base: diagonal inertia − dry flat-wing block
  , spDryCov   :: !Mat    -- ^ 3×3 dry-wing covariance
  , spFluidCov :: !Mat    -- ^ 3×3 fluid added-mass covariance
  , spRootH    :: !Double -- ^ wing root height above body origin [m]
  }

-- | Wing Jacobian row set at a given flap angle. Pure function of the
-- (constant) covariances + root height; the angle is the only per-step input.
wing :: Mat -> Mat -> Double -> Double -> Double -> (Mat,Mat,Mat)
wing dryCov fluidCov h side angle =
  let s=sin angle;c=cos angle
      z=[0,0,0];one=[1,0,0]
      joint a = if side<0 then [a,z] else [z,a]
      jx=[one,z,z,z,[h,s,0],[0,-side*c,0]]++joint z
      jy=[z,one,z,[-h,-s,0],z,[0,0,1]]++joint [0,-side*s,0]
      jz=[z,z,one,[0,side*c,0],[0,0,-1],z]++joint [0,c,0]
      dx=[z,z,z,z,[0,c,0],[0,side*s,0]]++joint z
      dy=[z,z,z,[0,-c,0],z,z]++joint [0,-side*c,0]
      dz=[z,z,z,[0,-side*s,0],z,z]++joint [0,-s,0]
      normal=[z,[-side*s,0,0],[c,0,0],[side*h*s,side,0],[0,0,-c],[0,0,-side*s]]++joint [0,1,0]
      dn=[z,[-side*c,0,0],[-s,0,0],[side*h*c,0,0],[0,0,s],[0,0,-side*c]]++joint z
      dryWing=foldl' matAdd (matZero 8 8) (map (gram dryCov) [jx,jy,jz])
      total=matAdd dryWing (gram fluidCov normal)
      slope=foldl' matAdd (derivative fluidCov normal dn)
        (zipWith (derivative dryCov) [jx,jy,jz] [dx,dy,dz])
  in (dryWing,total,slope)

-- | Precompute the constant-per-bird spatial data (covariance + base matrix).
precomputeSpatial :: WingModel -> Double -> Double -> (Double,Double,Double) -> Double -> SpatialPrecomp
precomputeSpatial model mass cg (ix,iy,iz) density =
  let wp=wmWing model
      n=16 :: Int
      sts=shapeStations wp
      stations=[(stationFieldFrom ssLeadX sts f,stationFieldFrom ssChordM sts f,wsShoulderM wp+wsSpanM wp*f)
               | i<-[0..n-1], let f=(fromIntegral i+0.5)/fromIntegral n]
      area=sum[c | (_,c,_)<-stations]
      dr=wsSpanM wp/fromIntegral n
      -- Uniform dry chord and flat-plate normal added mass have different
      -- second moments. Two-point quadrature reproduces each exactly.
      -- Each point Jacobian is affine in [1,radius,x]. Integrate those six
      -- moments once instead of allocating a full 8x8 matrix per mass point.
      covariance fluid = foldl' matAdd (matZero 3 3)
        [matScale weight (matOuter [1,r,-lead-c*(0.5+k/spread)-cg])
         | (lead,c,r)<-stations,k<-[-1,1],
           let weight=if fluid then density*pi*c*c*dr/8 else referenceWingMassKg*c/area/2,
           let spread=if fluid then sqrt 32 else sqrt 12]
      dryCov=covariance False; fluidCov=covariance True
      h=wsRootHeightM wp
      (flat,_,_)=wing dryCov fluidCov h (-1) 0
      (flatR,_,_)=wing dryCov fluidCov h 1 0
      dryFlat=matAdd flat flatR
      bodyOnly = matFromRows [[if i<6 && j<6 then matIndex dryFlat i j else 0 | j<-[0..7::Int]] | i<-[0..7::Int]]
      base=matSub (matDiagonal [mass,mass,mass,ix,iy,iz,reflectedDriveInertia,reflectedDriveInertia]) bodyOnly
  in SpatialPrecomp base dryCov fluidCov h

-- | Per-step spatial solve from precomputed constant data. Bit-identical to the
-- previous single-function formulation (same expressions, same order).
spatialSystemFrom :: SpatialPrecomp -> (Double,Double) -> [Double] -> Vec3 -> (Mat,[Double],[Double])
spatialSystemFrom pre (left,right) velocity (Vec3 gx gy gz) =
  let base=spBase pre
      (dryL,totalL,dl)=wing (spDryCov pre) (spFluidCov pre) (spRootH pre) (-1) left
      (dryR,totalR,drate)=wing (spDryCov pre) (spFluidCov pre) (spRootH pre) 1 right
      dry=matAdd base (matAdd dryL dryR)
      m=matAdd base (matAdd totalL totalR)
      mdot=matAdd (matScale (velocity!!6) dl) (matScale (velocity!!7) drate)
      momentum=multiply m velocity
      v=take 3 velocity; omega=take 3(drop 3 velocity)
      p=take 3 momentum; angular=take 3(drop 3 momentum)
      coadjoint=cross omega p ++ zipWith (+) (cross omega angular) (cross v p) ++ [0,0]
      -- The section polar already supplies the complete steady quarter-chord
      -- force/moment, including the Kutta circulation's cancellation of the
      -- potential-flow Munk couple. Adding v x p_fluid again gives a spurious
      -- pitch moment even at constant translation (and U*flap-rate recoil).
      -- Retain added acceleration, rotating-basis, joint and gyroscopic terms.
      fluidMomentum=multiply (matSub m dry) velocity
      polarOverlap=replicate 3 0 ++ cross v (take 3 fluidMomentum) ++ [0,0]
      -- Unknown body translation is an INERTIAL acceleration expressed in
      -- body axes, not the derivative of body-coordinate velocity. Remove
      -- its rotating-basis term from the Euler-Poincare inertial load.
      basis=multiply m (cross omega v ++ replicate 5 0)
      energyGradient=replicate 6 0 ++ [0.5*sum(zipWith (*) velocity (multiply d velocity)) | d<-[dl,drate]]
      bias=zipWith (-) (zipWith (+) (multiply mdot velocity) coadjoint)
             (zipWith (+) polarOverlap (zipWith (+) basis energyGradient))
      gravity=multiply dry ([gx,gy,gz]++replicate 5 0)
  in (m,bias,gravity)

-- | Memoised precompute keyed on the constant inputs. The same bird recurs every
-- step, so the covariance/flat-wing build runs once and is then shared. The
-- cache is semantically transparent: identical inputs always yield the same
-- 'SpatialPrecomp' (the key uses the model's stable identity, not structural Eq).
type SpatialKey = (StableName WingModel, Double, Double, (Double,Double,Double), Double)

{-# NOINLINE spatialCache #-}
spatialCache :: IORef [(SpatialKey, SpatialPrecomp)]
spatialCache = unsafePerformIO (newIORef [])

cachedPrecomputeSpatial :: WingModel -> Double -> Double -> (Double,Double,Double) -> Double -> SpatialPrecomp
cachedPrecomputeSpatial model mass cg inert density = unsafePerformIO $ do
  sn <- makeStableName model
  let key = (sn, mass, cg, inert, density)
  cache <- readIORef spatialCache
  case lookup key cache of
    Just pre -> pure pre
    Nothing -> do
      let pre = precomputeSpatial model mass cg inert density
      atomicModifyIORef' spatialCache (\cs -> (take 8 ((key,pre):cs), ()))
      pure pre

-- | The historical API, now split: precompute once (memoised) then solve.
spatialSystem :: WingModel -> Double -> Double -> (Double,Double,Double)
              -> Double -> (Double,Double) -> [Double] -> Vec3
              -> (Mat,[Double],[Double])
spatialSystem model mass cg inert density angles velocity g =
  spatialSystemFrom (cachedPrecomputeSpatial model mass cg inert density) angles velocity g

-- Rigid fan's normal added-air inertia, using its visible polygon and actual
-- incidence. As for the wings, fluid contributes kinetic energy, not weight.
-- Keep rotation/basis terms, but exclude the Munk couple already included
-- in the complete quarter-chord section polar (same convention as wings).
tailFluidInertia :: Double -> Double -> Double -> [Double] -> (Mat,[Double])
tailFluidInertia cg density incidence = rolledTailFluidInertia cg density incidence 0

rolledTailFluidInertia :: Double -> Double -> Double -> Double -> [Double] -> (Mat,[Double])
rolledTailFluidInertia cg density incidence roll velocity =
  let ci=cos incidence; si=sin incidence; z=[0,0,0]
      cr=cos roll; sr=sin roll
      pitchArm=tailRootX*(1-ci)+ci*cg
      -- Rotate both the membrane normal and r cross normal about the same
      -- body-X hinge used by the pressure and circulation patches.
      rows=[[-si,0,0],[-sr*ci,0,0],[cr*ci,0,0],[0,0,ci],
            [cr*pitchArm,-cr,-sr*si],[sr*pitchArm,-sr,cr*si],z,z]
      m=matScale density (gram tailFluidCovariance rows)
  in tailInertiaBias m velocity

-- Thin-plate added mass per area scales with the local chord. Each patch
-- reacts only along its own normal, with moments taken about the actual CG.
splitTailFluidInertia :: Double -> Double -> [(Double,Vec3,Vec3,Vec3,Double)] -> [Double] -> (Mat,[Double])
splitTailFluidInertia cg density patches = tailInertiaBias mass
  where
    contribution (area,Vec3 x y z,_,Vec3 nx ny nz,chord) =
      let normal = [nx,ny,nz]
          jac = normal ++ cross [x-cg,y,z] normal ++ [0,0]
      in matScale (density*pi*area*chord/4) (matOuter jac)
    mass = foldl' matAdd (matZero 8 8) (map contribution patches)

tailInertiaBias :: Mat -> [Double] -> (Mat,[Double])
tailInertiaBias m velocity =
  let momentum=multiply m velocity
      v=take 3 velocity; omega=take 3(drop 3 velocity)
      p=take 3 momentum; angular=take 3(drop 3 momentum)
      coadjoint=cross omega p ++ zipWith (+) (cross omega angular) (cross v p) ++ [0,0]
      basis=multiply m (cross omega v ++ replicate 5 0)
      polarOverlap=replicate 3 0 ++ cross v p ++ [0,0]
  in (m,zipWith (-) coadjoint (zipWith (+) basis polarOverlap))

-- Two-point chord quadrature reproduces the thin plate added mass and its
-- c^2/32 pitching variance. Span integration follows the actual fan edges.
tailFluidCovariance :: Mat
tailFluidCovariance =
  let ys=map snd tailOutline; lo=minimum ys; dy=(maximum ys-lo)/64
      edges=zip tailOutline (tail tailOutline++take 1 tailOutline)
      section y=sort [x0+(y-y0)*(x1-x0)/(y1-y0)
        | ((x0,y0),(x1,y1))<-edges, (y0<=y && y<y1)||(y1<=y && y<y0)]
      pairs (a:b:rest)=(a,b):pairs rest
      pairs _=[]
  in foldl' matAdd (matZero 3 3)
       [matScale (pi*c*c*dy/8) (matOuter [1,(a+b)/2+k*c/sqrt 32,y])
       | i<-[0..63::Int],let y=lo+(fromIntegral i+0.5)*dy,
         (a,b)<-pairs(section y),let c=b-a,k<-[-1,1]]
