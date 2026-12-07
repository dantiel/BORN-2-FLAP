module Main (main) where
import Born2Flap.Math.Model
import Control.Exception ( evaluate )

main :: IO ()
main = do
  putStrLn "forcing models..."
  mapM_ (\m -> do
            let mass = wmMassKg m
            evaluate mass
            putStrLn (wmName m ++ " -> " ++ show mass)) 
        [ ravenModel, prototypeModel, kestrelModel, turtleModel, kestrelLightModel, aetherMantaModel, duneModel, duneBackModel ]
  putStrLn "ALL MODELS OK"
