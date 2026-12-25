-- | 2D point-to-point tension membrane shape solver.
--
-- The wing half-planform is discretized into a chordwise x spanwise grid of
-- membrane points. Every point is coupled to its four neighbours by membrane
-- TENSION (a discrete Laplacian) and pulled toward a target surface (aero
-- bend/twist/camber + leg reflex) by a soft constraint. The leading edge
-- (rigid spar) and root (body attachment) are pinned; the trailing edge and
-- tip are free (Neumann). The result is ONE smooth sheet: the reflex hinge
-- diffuses through tension instead of creasing, camber builds as a natural
-- arch, and every point genuinely feels its neighbours (the "multipoint
-- membrane" that the reduced-order 1D strip model could not express).
module Born2Flap.Math.Membrane2D
  ( membraneChordPts
  , solveMembrane
  ) where

-- | Chordwise grid resolution (membrane points along the chord, LE -> TE).
membraneChordPts :: Int
membraneChordPts = 9

-- | Solve the 2D membrane for one half-wing.
--
-- Inputs are per-station (root -> tip, length @n@), already root-relative:
--
--   * @chords@  - station chord [m]
--   * @bend@    - flap deflection [m]
--   * @twist@   - washout [rad], nose-up + (geometric + elastic)
--   * @camber@  - signed camber f/c
--   * @reflex@  - leg-driven trailing-edge reflex [m]
--
-- Returns a flat deflection grid [m], row-major: index @= span*membraneChordPts
-- + chord@, length @n * membraneChordPts@. The LE column and root row are
-- pinned; the remaining points relax under tension + soft constraint.
solveMembrane :: [Double] -> [Double] -> [Double] -> [Double] -> [Double] -> [Double]
solveMembrane chords bend twist camber reflex
  | n < 2 = concat (replicate n (replicate m 0))
  | otherwise = concat zFinal
  where
    n = length chords
    m = membraneChordPts
    cxs = [ fromIntegral j / fromIntegral (m - 1) | j <- [0 .. m - 1] ]

    -- Target surface: superpose bend + quarter-chord twist + parabolic camber
    -- arch + waist-hinged reflex. This is what the membrane is pulled toward;
    -- the tension then smooths the reflex's sharp waist hinge into a diffused,
    -- natural curve while preserving the (already smooth) camber + twist.
    target i cx =
      let c  = chords !! i
          b  = bend   !! i
          tw = twist  !! i
          cb = camber !! i
          rf = reflex !! i
          zTwist  = - tw * c * (cx - 0.25)          -- nose-up -> TE drops, LE rises
          zCamber = cb * c * 4.0 * cx * (1.0 - cx)  -- arch, peak at mid-chord
          zReflex = rf * waistHinge cx              -- waist -> TE flap (free hinge)
      in b + zTwist + zCamber + zReflex

    -- Reflex is a flap hinged at the WAIST (mid root chord, cx=0.5): the LE
    -- -> waist arm is rigid/flat, only the hind edge aft of the waist rises.
    waistHinge cx = max 0.0 ((cx - 0.5) / 0.5)

    zt = [ [ target i cx | cx <- cxs ] | i <- [0 .. n - 1] ]

    -- Soft-constraint weight relative to tension. Higher = follow the target
    -- more rigidly (creases return); lower = smoother (tension dominates).
    w = 0.5

    -- Jacobi sweep. Pinned: LE column (j=0) and root row (i=0). Free edges
    -- (TE j=m-1, tip i=n-1) mirror their inner neighbour (Neumann = zero
    -- normal slope), so the sheet billows to a natural free edge.
    sweep z =
      [ [ update i j z | j <- [0 .. m - 1] ] | i <- [0 .. n - 1] ]
      where
        update i j z
          | j == 0 || i == 0 = zt !! i !! j
          | otherwise =
              let up    = z !! (i - 1) !! j
                  down  = if i + 1 < n then z !! (i + 1) !! j else z !! (i - 1) !! j
                  left  = z !! i !! (j - 1)
                  right = if j + 1 < m then z !! i !! (j + 1) else z !! i !! (j - 1)
                  s = up + down + left + right
                  val = zt !! i !! j
              in (s + w * val) / (4.0 + w)

    iter k z = if k <= (0 :: Int) then z else iter (k - 1) (sweep z)
    zFinal = iter 120 zt
