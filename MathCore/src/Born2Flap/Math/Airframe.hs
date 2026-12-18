-- Explicit dry mass budget. Collision geometry never enters these calculations.
module Born2Flap.Math.Airframe
  ( airframeInertia, airframeInertiaQuad, airframeMasses, fuselageDimensions
  , tailRootX, tailOutline, tailSamples
  , polygonSamples, polygonSamplesCoarse
  , mantaNoseX, mantaBodyOutline, mantaBodySamples
  , mantaTailRootX, mantaTailOutline, mantaTailSamples
  ) where
import Born2Flap.Math.Model (WingModel(..), kestrelGeometryScale)
import Born2Flap.Math.Planform

-- Provisional load-bearing core, metres. Decorative feather volume is not
-- uniformly filled with the 38 g of battery, servos, electronics and structure.
fuselageDimensions :: (Double,Double,Double)
fuselageDimensions = (0.42,0.03,0.03)

-- AetherManta lifting-body core (flat disc, dorsal/ventral membrane): the SVG
-- "fuselage membrane" is a lens 27.4 cm long x 20.7 cm wide, ~3 mm thick foam.
mantaFuselageDimensions :: (Double,Double,Double)
mantaFuselageDimensions = (0.274,0.207,0.003)

airframeMasses :: Int -> Double -> (Double,Double,Double)
airframeMasses wingCount total = (max 0.0001 (total-fromIntegral wingCount*wing-tailMass),wing,tailMass)
  where
    -- Preserve the legacy minimum-weight UI range without negative body mass.
    fraction = min 1 (total/0.0121)
    wing = referenceWingMassKg*fraction
    tailMass = 0.002*fraction

-- Actual membrane tail polygon from Born2FlapRavenCrow.cpp, in body metres.
-- The visible bird scales this polygon by 0.55; force area and lever arms must
-- follow that scale together. Mass remains the explicit 2 g component budget.
tailRootX :: Double
tailRootX = -0.38*kestrelGeometryScale

tailOutline :: [(Double,Double)]
tailOutline = [(mapX x*kestrelGeometryScale,y*1.15425/100*kestrelGeometryScale) | (x,y) <-
  [(-61.0013,5.5576),(-59.7605,0),(-61.0013,-5.5576),
   (-108.1518,-21.9963),(-109.8579,-17.1992),(-112.0293,0),
   (-109.8579,17.1992),(-108.1518,21.9963)]]
  where mapX x = (-38 + (x+61)/(-112.0293+61)*(-77.5+38))/100

-- Fan-triangulate a simple polygon from its first vertex into area-weighted
-- quadrature samples (area/3, centroid x, centroid y). Exact for the second
-- moments of a uniform sheet; the first vertex must be a star centre (root /
-- nose tip) so every fan triangle is non-degenerate.
polygonSamples :: [(Double,Double)] -> [(Double,Double,Double)]
polygonSamples poly = concat [tri a b c | (b,c) <- zip (drop 1 poly) (drop 2 poly)]
 where
  a = head poly
  tri (ax,ay) (bx,by) (cx,cy) =
   let area=abs ((bx-ax)*(cy-ay)-(by-ay)*(cx-ax))/2
   in [(area/3,wa*ax+wb*bx+wc*cx,wa*ay+wb*by+wc*cy) |
       (wa,wb,wc) <- [(2/3,1/6,1/6),(1/6,2/3,1/6),(1/6,1/6,2/3)]]

-- Coarse one-point (centroid) quadrature of the same fan triangulation: exact
-- for the sheet's area and first moments (uniform-membrane CG), at one third of
-- the sample count. Used for the manta's body + tail membranes, whose per-patch
-- edge sweeps dominate the manta physics step — 108+66 three-point samples
-- become 36+22 patches.
polygonSamplesCoarse :: [(Double,Double)] -> [(Double,Double,Double)]
polygonSamplesCoarse poly = concat [tri a b c | (b,c) <- zip (drop 1 poly) (drop 2 poly)]
 where
  a = head poly
  tri (ax,ay) (bx,by) (cx,cy) =
   let area=abs ((bx-ax)*(cy-ay)-(by-ay)*(cx-ax))/2
   in [(area,(ax+bx+cx)/3,(ay+by+cy)/3)]

-- Triangle quadrature exact for second moments of a uniform sheet.
tailSamples :: [(Double,Double,Double)]
tailSamples = polygonSamples (drop 1 tailOutline ++ take 1 tailOutline)

-- ---------------------------------------------------------------------------
-- AetherManta (bird model 6) rigid surfaces, in body metres. +X forward = nose,
-- CG at the origin; the same frame the fin (mantaMembraneWing) uses. Extracted
-- from Tools/_aether-manta.svg "fuselage membrane" + "tail membrane" (the
-- "right side" group mirrored across the sagittal centreline), matching the
-- C++ arrays in Born2FlapRavenCrow.cpp: nose at +0.17 m, tail base at -0.1028 m.
-- Both are FLAT horizontal membranes (normal +z), so they are genuine lifting
-- surfaces — the manta glides on its body, not on a slim kestrel fuselage.
-- ---------------------------------------------------------------------------

mantaNoseX :: Double
mantaNoseX = 0.17

mantaBodyOutline :: [(Double,Double)]
mantaBodyOutline =
  [ (0.170000,0.000000), (0.123500,0.090200), (0.116400,0.103700), (0.107200,0.101800)
  , (0.075100,0.094900), (0.054100,0.090300), (0.031200,0.085400), (-0.016500,0.075100)
  , (-0.039400,0.070100), (-0.078100,0.061600), (-0.092100,0.058500), (-0.104100,0.055600)
  , (-0.103000,0.000400)
  , (-0.104100,-0.055600), (-0.092100,-0.058500), (-0.078100,-0.061600), (-0.039400,-0.070100)
  , (-0.016500,-0.075100), (0.007400,-0.080200), (0.054100,-0.090300), (0.075100,-0.094900)
  , (0.107200,-0.101800), (0.116400,-0.103700), (0.123500,-0.090200)
  ]

mantaBodySamples :: [(Double,Double,Double)]
mantaBodySamples = polygonSamplesCoarse mantaBodyOutline

mantaTailRootX :: Double
mantaTailRootX = -0.1028

mantaTailOutline :: [(Double,Double)]
mantaTailOutline =
  [ (-0.102800,0.000000), (-0.111600,0.071100), (-0.120300,0.085500), (-0.139900,0.113300)
  , (-0.150100,0.126600), (-0.169900,0.151900), (-0.172500,0.148900), (-0.190300,0.129000)
  , (-0.203300,0.115500), (-0.232200,0.089000), (-0.245800,0.079300), (-0.281600,0.060200)
  , (-0.299500,0.052800), (-0.339600,0.041000), (-0.363300,0.036200), (-0.453300,0.024100)
  , (-0.525400,0.017200), (-0.669900,0.006500), (-0.728500,0.003000), (-0.783700,-0.000000)
  , (-0.728500,-0.003100), (-0.669900,-0.006600), (-0.525400,-0.017300), (-0.453300,-0.024200)
  , (-0.363300,-0.036300), (-0.339600,-0.041100), (-0.299500,-0.052900), (-0.281600,-0.060300)
  , (-0.245800,-0.079400), (-0.232200,-0.089100), (-0.203300,-0.115500), (-0.190300,-0.129100)
  , (-0.172500,-0.148900), (-0.169900,-0.152000), (-0.150100,-0.126700), (-0.139900,-0.113400)
  , (-0.120300,-0.085600), (-0.111600,-0.071200)
  ]

mantaTailSamples :: [(Double,Double,Double)]
mantaTailSamples = polygonSamplesCoarse mantaTailOutline

-- Dry locked-wing diagonal tensor about the requested total CG. The body
-- core centroid is solved from the component first moments, so subtracting
-- wing/tail mass does not also move or double-count the configured CG.
-- Wing roll second moment matches the hinge solver's planform integral.
-- The remaining off-diagonal and moving-CG terms are not modeled here.
airframeInertia :: WingModel -> Double -> Double -> (Double,Double,Double)
airframeInertia model total cgX = airframeInertiaModels [model] total cgX

-- | Four-wing (two wing-pair) dry tensor: the FRONT and BACK pairs each carry
-- their own two wings at their own fore/aft mount offset (@wsMountX@) and
-- spanwise lever arm, so the pitch/yaw inertia carries all four wings — the
-- back pair's extended membranes keep contributing lever arm even though each
-- wing is only ~5 g and the fuselage holds most of the weight.
airframeInertiaQuad :: WingModel -> WingModel -> Double -> Double -> (Double,Double,Double)
airframeInertiaQuad front back total cgX = airframeInertiaModels [front, back] total cgX

airframeInertiaModels :: [WingModel] -> Double -> Double -> (Double,Double,Double)
airframeInertiaModels models total cgX = (ix,iy,iz)
 where
  model = head models
  wingCount = 2 * length models
  (body,wing,tailMass)=airframeMasses wingCount total
  wp=wmWing model
  isManta = wmName model == "aether-manta"
  n=128 :: Int
  -- One half-wing's strip samples (left side) for one model; the `2*` factors
  -- below mirror the right wing. Each sample carries its per-strip mass, the
  -- fore/aft centroid (mount offset + chordwise LE/centroid), the spanwise
  -- lever arm, the root height and the analytic chordwise second moment.
  wingSamples m =
    let wm2=wmWing m
        strips=[(shapeChord wm2 f, shapeLeadingEdgeX wm2 f, wsShoulderM wm2+wsSpanM wm2*f) |
                i <- [0..n-1], let f=(fromIntegral i+0.5)/fromIntegral n]
        area=sum [c | (c,_,_) <- strips]
        mountX=wsMountX wm2
        z=wsRootHeightM wm2
    in [(wing*c/area, mountX-lead-c/2, r, z, c*c/12) | (c,lead,r) <- strips]
  wings = concatMap wingSamples models
  tailSamp = if isManta then mantaTailSamples else tailSamples
  ta=sum [w | (w,_,_) <- tailSamp]
  legacyTailScale=if isManta || wmName model `elem` ["kestrel","kestrel-light"] then 1 else 1/kestrelGeometryScale
  ts=[(tailMass*w/ta,x*legacyTailScale,y*legacyTailScale) | (w,x,y) <- tailSamp]
  bodyX=(total*cgX-2*sum [m*x | (m,x,_,_,_) <- wings]-sum [m*x | (m,x,_) <- ts])/body
  bodyZ= -(2*sum [m*z | (m,_,_,z,_) <- wings])/body
  (len,width,height)=if isManta then mantaFuselageDimensions else fuselageDimensions
  -- All inertias use the same centre of mass, including the vertical offset.
  -- The /25 core factor models the mass as concentrated toward the spine
  -- (battery/servo near the shoulder) rather than filling the 0.42 m feather
  -- shell uniformly (a uniform box would be /12). Kept at /25 so the fuselage
  -- stays rotationally light — lively pitch/roll from the flap stroke. The
  -- "heavy / alive" momentum feel comes from the translational total mass
  -- (kinetic energy), never from rotational inertia.
  bx=body*(width*width+height*height)/25 + body*bodyZ*bodyZ
  by=body*(len*len+height*height)/25 + body*((bodyX-cgX)^2+bodyZ*bodyZ)
  bz=body*(len*len+width*width)/25 + body*(bodyX-cgX)^2
  ix=bx+2*sum [m*(r*r+z*z) | (m,_,r,z,_) <- wings]+sum [m*y*y | (m,_,y) <- ts]
  iy=by+2*sum [m*((x-cgX)^2+variance+z*z) | (m,x,_,z,variance) <- wings]+sum [m*(x-cgX)^2 | (m,x,_) <- ts]
  iz=bz+2*sum [m*((x-cgX)^2+variance+r*r) | (m,x,r,_,variance) <- wings]+sum [m*((x-cgX)^2+y*y) | (m,x,y) <- ts]