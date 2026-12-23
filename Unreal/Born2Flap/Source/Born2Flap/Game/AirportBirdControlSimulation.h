// AirportBirdControlSimulation.h — Murex bird-strike prevention simulation.
//
// Header-only, like HarvestWatchSimulation.h. The whole aerodrome core
// (±1950 m) must stay bird-free, but a single ornithopter can only guard one
// sector at a time. Birds therefore fall into two populations:
//   * LANDED birds (Feeding/Hopping) already inside the perimeter fence, and
//   * INCOMING flocks (Approaching) flying in from beyond the fence.
// The pilot herds landed birds OUT across the fence and turns inbound flocks
// back before they cross it. A bird driven past the fence becomes "Driven"
// (counted as cleared) and later respawns as a fresh inbound flock, so the
// pressure never stops — the shift is won by keeping the score (an airspace-
// clear meter) high until the patrol timer runs out.
//
// Coordinates are centimetres, matching create_murex_map.py: the fence is a
// square at |X|,|Y| = FENCE, the runway runs along +X between ±160000 cm.

#pragma once
#include "CoreMinimal.h"

namespace AirportBirdControl
{

constexpr double FENCE = 195000.0;      // cm — security perimeter half-extent
constexpr double RUNWAY_X0 = -160000.0;
constexpr double RUNWAY_X1 = 160000.0;

enum class EState { Feeding, Hopping, Fleeing, Circling, Returning, Approaching, Feinting, Driven };
enum class EKind  { Crow, Gull, Pigeon, Starling };

inline bool Airborne(EState S)
{
    return S == EState::Fleeing || S == EState::Circling || S == EState::Returning ||
           S == EState::Approaching || S == EState::Feinting;
}

inline bool Inside(const FVector& P)
{
    return FMath::Abs(P.X) < FENCE && FMath::Abs(P.Y) < FENCE;
}

struct FZone
{
    const TCHAR* Name;   // short HUD label
    FVector Center;      // cm, ground level
    int32 Landed;        // initial grounded birds
    int32 Incoming;      // initial inbound flocks
    EKind Kind;          // dominant species
};

// Eight watch sectors: the two runway approach corridors (the critical
// airspace), the wetland basins and hangar/apron edges along the perimeter
// fence, and the apron interior where birds have already settled.
const FZone Zones[8] = {
    { TEXT("WEST APPROACH"),   FVector(-188000,       0, 0), 1, 3, EKind::Gull     },
    { TEXT("EAST APPROACH"),   FVector( 188000,       0, 0), 1, 3, EKind::Gull     },
    { TEXT("NORTH BASIN"),     FVector(-150000,  150000, 0), 2, 2, EKind::Gull     },
    { TEXT("NORTH-EAST FENCE"),FVector( 135000,  145000, 0), 2, 2, EKind::Starling },
    { TEXT("HANGAR ROW"),      FVector( 110000, -110000, 0), 3, 1, EKind::Pigeon   },
    { TEXT("APRON"),           FVector( -90000,  -30000, 0), 3, 1, EKind::Crow     },
    { TEXT("SOUTH BASIN"),     FVector( 150000, -140000, 0), 2, 2, EKind::Gull     },
    { TEXT("SOUTH-WEST FENCE"),FVector(-130000, -150000, 0), 2, 2, EKind::Crow     },
};
constexpr int32 ZoneCount = 8;

struct FBird
{
    FVector Position = FVector::ZeroVector, Target = FVector::ZeroVector,
            Velocity = FVector::ZeroVector, HopStart = FVector::ZeroVector;
    EState State = EState::Feeding;
    EKind  Kind  = EKind::Crow;
    int32  Zone  = 0;
    float  Timer = 0, Linger = 0, Yaw = 0, Bank = 0, HeadYaw = 0, Phase = 0,
           Boldness = 0, FlightTime = 0, DecisionCooldown = 0;
    bool   Decoy = false;
};

struct FRound
{
    TArray<FBird> Birds;
    FRandomStream Random{ 290926 };
    double Score = 1000, Remaining = 240, Time = 0;
    int32 Cleared = 0, Intercepted = 0, Landed = 0, Scares = 0, Alarms = 0;
    bool Running = false, Finished = false;

    // The point an inbound flock aims for: approach corridors target the runway
    // thresholds, every other sector its own centre (grass/apron edge).
    FVector ZoneTarget(int32 Z) const
    {
        if (Z == 0) return FVector(-155000, 0, 0);
        if (Z == 1) return FVector( 155000, 0, 0);
        return Zones[Z].Center;
    }

    // A spot beyond the perimeter fence on the side the sector faces.
    FVector OutsidePoint(int32 Z, int32 I) const
    {
        const FVector T = ZoneTarget(Z);
        FVector P = T;
        const double ax = FMath::Abs(T.X), ay = FMath::Abs(T.Y);
        if (ax >= ay)
            P.X = (T.X >= 0 ? 1.0 : -1.0) * (FENCE + 22000 + (I % 3) * 7000 + Random.FRandRange(0, 4000));
        else
            P.Y = (T.Y >= 0 ? 1.0 : -1.0) * (FENCE + 22000 + (I % 3) * 7000 + Random.FRandRange(0, 4000));
        P.Z = 2600 + (I % 3) * 400 + Random.FRandRange(0, 500);
        return P;
    }

    // Grounded scatter around a sector centre (inside the fence).
    FVector FeedSpot(int32 Z, int32 I) const
    {
        const FZone& Zn = Zones[Z];
        FVector P = Zn.Center;
        P.X += Random.FRandRange(-9000, 9000);
        P.Y += Random.FRandRange(-9000, 9000);
        // Keep bodies clear of the runway strip and taxi spine so feeding birds
        // read as "on the grass", not parked on the active pavement.
        if (FMath::Abs(P.X) < 162000 && FMath::Abs(P.Y) < 6000)
            P.Y = (I % 2 ? 1.0 : -1.0) * 6500;
        else if (P.Y > -12000 && P.Y < -5000 && FMath::Abs(P.X) < 160000)
            P.Y = (I % 2 ? 3500 : -14500);
        P.Z = 50 + (I % 4) * 2;
        return P;
    }

    // The nearest point just OUTSIDE the fence (for herding birds out).
    FVector NearestExit(const FVector& P) const
    {
        const double dxn = P.X + FENCE, dxp = FENCE - P.X;
        const double dyn = P.Y + FENCE, dyp = FENCE - P.Y;
        const double m = FMath::Min(FMath::Min(dxn, dxp), FMath::Min(dyn, dyp));
        if (m == dxn) return FVector(-FENCE - 9000, P.Y, 0);
        if (m == dxp) return FVector( FENCE + 9000, P.Y, 0);
        if (m == dyn) return FVector(P.X, -FENCE - 9000, 0);
        return FVector(P.X, FENCE + 9000, 0);
    }

    FVector EscapePoint(const FBird& B, const FVector& Falcon) const
    {
        FVector Away = (B.Position - Falcon).GetSafeNormal2D();
        if (Away.IsNearlyZero()) Away = FVector(1, 0, 0);
        FVector Dir;
        if (Inside(B.Position))
        {
            // Herd grounded birds toward the nearest fence exit; mostly straight
            // away from the predator so a sloppy approach still pushes them out.
            FVector Exit = (NearestExit(B.Position) - B.Position);
            Exit.Z = 0;
            if (!Exit.IsNearlyZero()) Exit = Exit.GetSafeNormal2D();
            Dir = (Away * 0.72 + Exit * 0.28).GetSafeNormal2D();
        }
        else
        {
            // Already outside (an inbound flock turned back): push further out,
            // away from the aerodrome centre, rather than drifting back in.
            FVector Radial = FVector(B.Position.X, B.Position.Y, 0).GetSafeNormal2D();
            Dir = (Away * 0.6 + Radial * 0.4).GetSafeNormal2D();
        }
        FVector P = B.Position + Dir * 9000;
        P.X = FMath::Clamp(P.X, -FENCE - 24000, FENCE + 24000);
        P.Y = FMath::Clamp(P.Y, -FENCE - 24000, FENCE + 24000);
        P.Z = 1700 + B.Boldness * 600;
        return P;
    }

    void Reset()
    {
        *this = FRound();
        for (int32 Z = 0; Z < ZoneCount; ++Z)
        {
            const FZone& Zn = Zones[Z];
            for (int32 I = 0; I < Zn.Landed; ++I)
            {
                FBird B;
                B.Zone = Z; B.Kind = Zn.Kind; B.State = EState::Feeding;
                B.Position = FeedSpot(Z, I); B.Target = B.Position;
                B.Timer = Random.FRandRange(.6, 2.8);
                B.Yaw = Random.FRandRange(-180, 180);
                B.Boldness = Random.FRandRange(.1, .95);
                B.Phase = Random.FRandRange(0, 2 * PI);
                B.Decoy = (I % 5) == 1;
                Birds.Add(B);
            }
            for (int32 I = 0; I < Zn.Incoming; ++I)
            {
                FBird B;
                B.Zone = Z; B.Kind = Zn.Kind; B.State = EState::Approaching;
                B.Position = OutsidePoint(Z, I); B.Target = ZoneTarget(Z);
                B.Timer = 60;
                B.Yaw = (B.Target - B.Position).Rotation().Yaw;
                B.Boldness = Random.FRandRange(.2, .9);
                B.Phase = Random.FRandRange(0, 2 * PI);
                Birds.Add(B);
            }
        }
    }

    void Flee(FBird& B, const FVector& Falcon, bool Alarm)
    {
        B.State = EState::Fleeing;
        B.Target = EscapePoint(B, Falcon);
        B.Timer = 14 - 5 * B.Boldness + Random.FRandRange(0, 4);
        B.FlightTime = 0; B.Linger = 0;
        ++Scares; if (Alarm) ++Alarms;
    }

    void BeginReturn(FBird& B)
    {
        B.Target = FeedSpot(B.Zone, FMath::RandRange(0, 99));
        B.State = EState::Returning; B.FlightTime = 0;
    }

    // Counts used by the HUD: grounded/feeding birds inside (bird-strike risk),
    // and inbound flocks still outside the fence.
    int32 BirdsInside() const
    {
        int32 N = 0;
        for (const FBird& B : Birds)
            if ((B.State == EState::Feeding || B.State == EState::Hopping) ||
                (B.State == EState::Approaching && Inside(B.Position))) ++N;
        return N;
    }
    int32 FlocksInbound() const
    {
        int32 N = 0;
        for (const FBird& B : Birds)
            if (B.State == EState::Approaching && !Inside(B.Position)) ++N;
        return N;
    }

    // The most urgent sector: weights landed birds and inbound flocks so the
    // rotating "NEXT" alert naturally cycles around the airport.
    int32 AlertZone() const
    {
        int32 Best = 0; double BestValue = -1e9;
        for (int32 Z = 0; Z < ZoneCount; ++Z)
        {
            int32 Grounded = 0, Inbound = 0;
            for (const FBird& B : Birds)
            {
                if (B.Zone != Z) continue;
                if (B.State == EState::Feeding || B.State == EState::Hopping) ++Grounded;
                if (B.State == EState::Approaching) ++Inbound;
            }
            const double Value = Grounded * 1000 + Inbound * 1800;
            if (Value > BestValue) { BestValue = Value; Best = Z; }
        }
        return Best;
    }

    int32 NearestZone(const FVector& P) const
    {
        int32 Best = 0; double BestD = 1e18;
        for (int32 Z = 0; Z < ZoneCount; ++Z)
        {
            const double D = FVector::DistSquared2D(P, Zones[Z].Center);
            if (D < BestD) { BestD = D; Best = Z; }
        }
        return Best;
    }

    // Fixed 50 ms steps keep decisions independent of the render rate.
    void Step(float Dt, const FVector& Falcon, bool Threat, const FVector& FalconVelocity = FVector::ZeroVector)
    {
        if (Dt <= 0) return;
        Time += Dt;
        const bool Scoring = Running && !Finished;
        const double ScoreDt = Scoring ? FMath::Min(double(Dt), Remaining) : 0;
        if (Scoring) Remaining = FMath::Max(0.0, Remaining - ScoreDt);

        TArray<FVector> Warnings;
        if (Threat)
            for (const FBird& B : Birds)
                if (!Airborne(B.State) && FVector::DistSquared(B.Position, Falcon) < FMath::Square(4200.))
                    Warnings.Add(B.Position);

        for (FBird& B : Birds)
        {
            B.DecisionCooldown -= Dt;
            const FVector Predicted = Falcon + FalconVelocity * .45;
            const double Distance = FMath::Min(FVector::Dist(B.Position, Falcon), FVector::Dist(B.Position, Predicted));
            const double Radius = 4200 - 1000 * B.Boldness;

            bool Alarm = false;
            if (!Airborne(B.State))
                for (const FVector& P : Warnings)
                    if (FVector::DistSquared(P, B.Position) < FMath::Square(2200.) && FVector::DistSquared(P, B.Position) > 1)
                    { Alarm = true; break; }

            // A grounded bird scares off; an inbound flock turns back.
            if (Threat && (B.State == EState::Feeding || B.State == EState::Hopping ||
                           B.State == EState::Approaching || B.State == EState::Returning) &&
                Distance < Radius)
            {
                if (B.State == EState::Approaching) ++Intercepted;
                Flee(B, Predicted, Alarm && Distance >= Radius);
            }
            else if (Threat && B.DecisionCooldown <= 0)
            {
                if ((B.State == EState::Fleeing || B.State == EState::Circling) && Distance < Radius)
                {
                    B.State = EState::Fleeing;
                    B.Target = EscapePoint(B, Predicted);
                    B.Timer = FMath::Max(B.Timer, 2.f);
                    B.DecisionCooldown = .9f;
                }
            }

            B.Timer -= Dt;

            // Sentry head-tracking toward the approaching ornithopter.
            const float Look = Threat && Distance < 9000
                ? FMath::Clamp(float(FMath::FindDeltaAngleDegrees(double(B.Yaw), (Falcon - B.Position).Rotation().Yaw)), -65.f, 65.f)
                : FMath::Sin(Time * 1.8 + B.Phase) * 32;
            B.HeadYaw = FMath::FInterpTo(B.HeadYaw, Look, Dt, 5);

            if (B.State == EState::Feeding)
            {
                B.Linger += Dt;
                if (Scoring) Score = FMath::Max(0.0, Score - ScoreDt * 1.4);
                if (B.Timer <= 0)
                {
                    if (Random.FRand() < .2f) { B.State = EState::Returning; B.Target = FeedSpot(B.Zone, FMath::RandRange(0, 99)); B.FlightTime = 0; }
                    else
                    {
                        B.HopStart = B.Position;
                        B.Target = B.Position + FVector(Random.FRandRange(-320, 320), Random.FRandRange(-320, 320), 0);
                        B.Timer = .55f; B.State = EState::Hopping;
                    }
                }
            }
            else if (B.State == EState::Hopping)
            {
                const float T = FMath::Clamp(1 - B.Timer / .55f, 0.f, 1.f);
                B.Position = FMath::Lerp(B.HopStart, B.Target, T) + FVector(0, 0, 32 * FMath::Sin(T * PI));
                if (B.Timer <= 0) { B.Position = B.Target; B.State = EState::Feeding; B.Timer = Random.FRandRange(.8, 2.7); }
            }

            if (B.State == EState::Approaching)
            {
                // Fly in from beyond the fence toward the sector target. On
                // reaching it the flock lands and becomes a grounded hazard.
                if (FVector::DistSquared2D(B.Position, B.Target) < FMath::Square(2400.))
                {
                    B.State = EState::Feeding; B.Timer = Random.FRandRange(1.5, 4.5);
                    B.Position = FeedSpot(B.Zone, FMath::RandRange(0, 99));
                    B.Velocity = FVector::ZeroVector; B.Bank = 0; ++Landed;
                }
            }

            if (Airborne(B.State))
            {
                B.FlightTime += Dt;
                if (B.State == EState::Fleeing && FVector::DistSquared2D(B.Position, B.Target) < FMath::Square(650.))
                    B.State = EState::Circling;

                // Driven out past the fence: cleared, then respawns as a new
                // inbound flock after a short cooldown (the pressure returns).
                if (B.State == EState::Circling && !Inside(B.Position))
                {
                    B.State = EState::Driven; B.Timer = 1.2f; ++Cleared;
                    if (Scoring) Score = FMath::Min(1000.0, Score + 8.0);
                }
                if (B.State == EState::Driven)
                {
                    B.Velocity = FVector::ZeroVector; B.Bank = 0;
                    if (B.Timer <= 0)
                    {
                        B.State = EState::Approaching;
                        B.Position = OutsidePoint(B.Zone, FMath::RandRange(0, 99));
                        B.Target = ZoneTarget(B.Zone);
                        B.Timer = 60;
                    }
                    continue;
                }

                if ((B.State == EState::Fleeing || B.State == EState::Circling) && B.Timer <= 0)
                {
                    if (!Inside(B.Position)) { B.State = EState::Driven; B.Timer = 1.2f; ++Cleared; if (Scoring) Score = FMath::Min(1000.0, Score + 8.0); }
                    else BeginReturn(B);
                }
                if (B.State == EState::Feinting && B.Timer <= 0) BeginReturn(B);

                FVector Destination = B.Target;
                if (B.State == EState::Circling)
                {
                    const double Angle = Time * .8 + B.Phase;
                    Destination = B.Target + FVector(FMath::Cos(Angle) * 1300, FMath::Sin(Angle) * 700, FMath::Sin(Angle * 1.7) * 160);
                }
                else if (B.State == EState::Feinting)
                {
                    FVector Side = FVector::CrossProduct(FalconVelocity.GetSafeNormal2D(), FVector::UpVector);
                    if (Side.IsNearlyZero()) Side = FVector(1, 0, 0);
                    Destination = Falcon + Side * (B.Phase > PI ? -3200 : 3200) + FVector(0, 0, 700);
                    Destination.Z = FMath::Clamp(Destination.Z, 1200., 2800.);
                }
                else if (B.State == EState::Returning)
                {
                    const double D = FVector::Dist2D(B.Position, B.Target);
                    Destination.Z += 1050 * FMath::SmoothStep(250., 1800., D);
                }

                FVector Delta = Destination - B.Position;
                const double Speed = B.State == EState::Returning ? 760 : (B.State == EState::Approaching ? 950 : 1200);
                const FVector Desired = Delta.GetSafeNormal() * FMath::Min(Speed, Delta.Size() * 2.5);
                B.Velocity = FMath::VInterpTo(B.Velocity, Desired, Dt, 3.5);
                B.Position += B.Velocity * Dt;
                const float OldYaw = B.Yaw;
                if (B.Velocity.SizeSquared2D() > 1) B.Yaw = FMath::FixedTurn(B.Yaw, B.Velocity.Rotation().Yaw, Dt * 220);
                B.Bank = FMath::FInterpTo(B.Bank, FMath::Clamp(FMath::FindDeltaAngleDegrees(OldYaw, B.Yaw) * 3, -28.f, 28.f), Dt, 5);

                if (B.State == EState::Returning && FVector::DistSquared2D(B.Position, B.Target) < FMath::Square(24.))
                {
                    B.State = EState::Feeding; B.Timer = Random.FRandRange(1.5, 4.5);
                    B.Position = B.Target; B.Velocity = FVector::ZeroVector; B.Bank = 0; B.Linger = 0;
                }
            }
            else
            {
                B.Bank = 0; B.Velocity = FVector::ZeroVector;
                if (B.State == EState::Hopping) B.Yaw = FMath::FixedTurn(B.Yaw, (B.Target - B.HopStart).Rotation().Yaw, Dt * 240);
            }
        }

        if (Scoring && Remaining <= 0) { Finished = true; Running = false; }
    }
};

} // namespace AirportBirdControl