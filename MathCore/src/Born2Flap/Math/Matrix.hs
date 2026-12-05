{-# LANGUAGE BangPatterns #-}
-- | Small dense matrices (8x8 spatial mass, 3x3 covariance, 12x12 Newton
-- Jacobian) as flat row-major unboxed arrays. Replaces [[Double]] so matrix
-- construction and mat-vec solves are allocation-light and cache-friendly.
-- Arithmetic order is preserved bit-identically with the previous list
-- formulation (left-fold dot products, same Gaussian pivot selection).
module Born2Flap.Math.Matrix
  ( Mat(..)
  , matFromRows
  , matIndex, matToLists
  , matZero, matDiagonal, matOuter
  , matAdd, matSub, matScale, matMulVec
  ) where

import Data.Array.Unboxed (UArray, listArray)
import Data.Array.Base (unsafeAt)

data Mat = Mat { matRows :: !Int, matCols :: !Int, matElems :: !(UArray Int Double) }
  deriving (Show)

-- | Row-major matrix from a list of equal-length rows.
matFromRows :: [[Double]] -> Mat
matFromRows [] = Mat 0 0 (listArray (0,-1) [])
matFromRows rows@(r0:_) =
  let n = length rows
      m = length r0
  in Mat n m (listArray (0, n*m - 1) (concat rows))

matIndex :: Mat -> Int -> Int -> Double
matIndex (Mat _ c a) i j = unsafeAt a (i*c + j)

-- | Row-major list-of-lists view (for test property checks that still reason
-- in [[Double]] terms).
matToLists :: Mat -> [[Double]]
matToLists (Mat r c a) = [[unsafeAt a (i*c + j) | j <- [0..c-1]] | i <- [0..r-1]]

matZero :: Int -> Int -> Mat
matZero n m = Mat n m (listArray (0, n*m - 1) (replicate (n*m) 0))

matDiagonal :: [Double] -> Mat
matDiagonal ds =
  let n = length ds
      flat = concat [[if i == j then d else 0 | j <- [0..n-1]] | (i,d) <- zip [0..] ds]
  in Mat n n (listArray (0, n*n - 1) flat)

matOuter :: [Double] -> Mat
matOuter v =
  let n = length v
      flat = concat [[a*b | b <- v] | a <- v]
  in Mat n n (listArray (0, n*n - 1) flat)

matAdd :: Mat -> Mat -> Mat
matAdd (Mat r c a) (Mat _ _ b) =
  Mat r c (listArray (0, r*c - 1) [unsafeAt a i + unsafeAt b i | i <- [0..r*c-1]])

matSub :: Mat -> Mat -> Mat
matSub (Mat r c a) (Mat _ _ b) =
  Mat r c (listArray (0, r*c - 1) [unsafeAt a i - unsafeAt b i | i <- [0..r*c-1]])

matScale :: Double -> Mat -> Mat
matScale s (Mat r c a) =
  Mat r c (listArray (0, r*c - 1) [s * unsafeAt a i | i <- [0..r*c-1]])

-- | Matrix-vector product. Single pass over the vector with a left-fold dot
-- product: allocation-free (no zipWith thunks, no index array) and bit-identical
-- to the previous @map (sum . zipWith (*) v) m@ grouping.
matMulVec :: Mat -> [Double] -> [Double]
matMulVec (Mat r c a) v =
  [ let go !acc !j (x:xs)
          | j >= c = acc
          | otherwise = go (acc + x * unsafeAt a (i*c + j)) (j+1) xs
        go !acc _ [] = acc
    in go 0 0 v
  | i <- [0..r-1] ]