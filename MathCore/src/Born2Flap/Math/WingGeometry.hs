-- Shared deformed section geometry for aerodynamics and fluid inertia.
-- Coordinates are body-frame SI; positive stroke raises either wing.
module Born2Flap.Math.WingGeometry
  ( SectionFrame(..), sectionFrame, sectionPoint, pointJacobian
  , add, sub, scale, dot, cross, rotateAxis, rotateX
  ) where

import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Planform

data SectionFrame = SectionFrame
  { sfLeadingEdge :: !Vec3, sfChord :: !Vec3, sfSpan :: !Vec3
  , sfNormal :: !Vec3, sfHingeAxis :: !Vec3, sfBendAxis :: !Vec3
  , sfBendNormal :: !Vec3
  } deriving (Eq,Show)

add,sub,cross :: Vec3 -> Vec3 -> Vec3
add (Vec3 a b c) (Vec3 d e f)=Vec3 (a+d) (b+e) (c+f)
{-# INLINE add #-}
sub a b=add a(scale (-1) b)
{-# INLINE sub #-}
cross (Vec3 a b c) (Vec3 d e f)=Vec3 (b*f-c*e) (c*d-a*f) (a*e-b*d)
{-# INLINE cross #-}
scale :: Double -> Vec3 -> Vec3
scale s (Vec3 a b c)=Vec3 (s*a) (s*b) (s*c)
{-# INLINE scale #-}
dot :: Vec3 -> Vec3 -> Double
dot (Vec3 a b c) (Vec3 d e f)=a*d+b*e+c*f
{-# INLINE dot #-}
rotateX :: Double -> Vec3 -> Vec3
rotateX a (Vec3 x y z)=Vec3 x (cos a*y-sin a*z) (sin a*y+cos a*z)
{-# INLINE rotateX #-}
rotateAxis :: Double -> Vec3 -> Vec3 -> Vec3
rotateAxis a axis v=add (scale (cos a) v)
  (add (scale (sin a) (cross axis v)) (scale ((1-cos a)*dot axis v) axis))
{-# INLINE rotateAxis #-}

sectionFrame :: WingShape -> SpanStation -> Double -> Double -> Double
             -> Double -> Double -> Double -> SectionFrame
sectionFrame wp station side stroke incidence bend slope twist =
  let rad x=x*pi/180
      mount=rad(wsMountAngleDeg wp); servo=rad(wsServoPitchDeg wp)
      sweep0=mount+rad(wsArmAngleDeg wp)
      sweep=sweep0+spanSweep station
      axis=Vec3 (cos mount*cos servo) (side*sin mount*cos servo) (sin servo)
      turn=rotateAxis (side*stroke) axis
      dihedral=spanDihed station+atan slope
      chord0=Vec3 (cos sweep) (side*sin sweep) 0
      bendAxis=scale side chord0
      spanFlat=Vec3 (-sin sweep) (side*cos sweep) 0
      span0=rotateAxis dihedral bendAxis spanFlat
      normal0=rotateAxis dihedral bendAxis (Vec3 0 0 1)
      angle=incidence+spanTwist station+twist+servo+rad(wsWingPitchDeg wp)
      chord=add (scale (cos angle)(turn chord0)) (scale (sin angle)(turn normal0))
      normal=add (scale (cos angle)(turn normal0)) (scale (-sin angle)(turn chord0))
      spanRest=rotateAxis (spanDihed station) bendAxis (Vec3 (-sin sweep0) (side*cos sweep0) 0)
      bendNormal=turn(rotateAxis (spanDihed station) bendAxis (Vec3 0 0 1))
      radius=wsShoulderM wp+wsSpanM wp*spanFraction station
      leading=add (Vec3 (wsMountX wp) 0 (wsRootHeightM wp))
        (add (turn (add (Vec3 (-spanLeadX station) 0 0) (scale radius spanRest)))
             (scale bend bendNormal))
  in SectionFrame leading chord (turn span0) normal axis (turn bendAxis) bendNormal

sectionPoint :: Double -> Double -> SectionFrame -> Vec3
sectionPoint chord fraction frame=sub (sfLeadingEdge frame) (scale (fraction*chord)(sfChord frame))

-- Exact velocity Jacobians used by the strip solver. b/t/s are modal shapes;
-- the returned columns are hinge, tip bending and tip torsion velocities.
pointJacobian :: Double -> Double -> Double -> Double -> Double -> Double
              -> SectionFrame -> Vec3 -> (Vec3,Vec3,Vec3)
pointJacobian side rootHeight bendShape slopeShape twistShape slope frame point =
  let hinge=scale side(cross (sfHingeAxis frame)(sub point(Vec3 0 0 rootHeight)))
      offset=sub point(sfLeadingEdge frame)
      bending=add (scale bendShape(sfBendNormal frame))
        (scale (slopeShape/(1+slope*slope))(cross (sfBendAxis frame) offset))
      twisting=scale (-side*twistShape)(cross (sfSpan frame) offset)
  in (hinge,bending,twisting)