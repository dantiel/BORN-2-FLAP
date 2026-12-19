#include "Game/Born2FlapHUD.h"
#include "Game/Born2FlapHarvestWatch.h"
#include "Game/Born2FlapAirportBirdControl.h"
#include "Flight/Born2FlapFlightPawn.h"
#include "Game/Born2FlapGameMode.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Input/Born2FlapRcController.h"
#include "Input/Born2FlapKeybinds.h"
#include "World/Born2FlapValley.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Racing/Born2FlapRacing.h"
#include "Kismet/GameplayStatics.h"
#include "UI/Born2FlapI18n.h"
#include "Rendering/Born2FlapGraphics.h"

void ABorn2FlapHUD::BeginPlay()
{
    Super::BeginPlay();
    bShowFps = Born2FlapGraphics::LoadShowFps();
}

void ABorn2FlapHUD::DrawHUD()
{
    Super::DrawHUD();
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FCoastTest"))) return;
    if (!Canvas)
        return;
    auto *Bird = Cast<ABorn2FlapFlightPawn>(GetOwningPawn());
    if (!Bird)
        return;
    // A gameplay boundary notice, also visible with the semantic/Brain HUD.
    // Use canvas text rather than development-only debug messages.
    if(const auto* Mode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());Mode && Mode->IsCoastLevel())
    {
        const FVector Position=Bird->GetActorLocation();
        if(Position.X>90000 && Position.Y>-3000 && !Bird->IsUIHidden())
            DrawText(TEXT("RESTRICTED AIRSPACE AHEAD - TURN BACK"),FLinearColor(.95,.72,.3),
                Canvas->SizeX*.5f-225,Canvas->SizeY*.22f,GEngine->GetMediumFont(),1.f);
    }
    if(const auto* Mode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());Mode && Mode->IsHarvestWatch() && !Mode->IsMenuOpen() && !Bird->IsUIHidden() && !Bird->IsFlightSettingsOpen())
        if(TActorIterator<ABorn2FlapHarvestWatch> It(GetWorld()); It)
        {
            const float X=Canvas->SizeX*.5f-390,Y=Canvas->SizeY-150;
            DrawRect(FLinearColor(.015,.025,.018,.88),X-12,Y-8,805,62);
            DrawText(It->Status(),FLinearColor(.93,.85,.60),X,Y,GEngine->GetSmallFont(),1.f);
            DrawText(It->PlotStatus(),FLinearColor(.77,.84,.72),X,Y+28,GEngine->GetSmallFont(),.86f);
        }
    if(const auto* Mode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());Mode && Mode->IsAirportBirdControl() && !Mode->IsMenuOpen() && !Bird->IsUIHidden() && !Bird->IsFlightSettingsOpen())
        if(TActorIterator<ABorn2FlapAirportBirdControl> It(GetWorld()); It)
        {
            const float X=Canvas->SizeX*.5f-390,Y=Canvas->SizeY-150;
            DrawRect(FLinearColor(.015,.025,.018,.88),X-12,Y-8,805,62);
            DrawText(It->Status(),FLinearColor(.93,.85,.60),X,Y,GEngine->GetSmallFont(),1.f);
            DrawText(It->SectorStatus(),FLinearColor(.77,.84,.72),X,Y+28,GEngine->GetSmallFont(),.86f);
        }
    // F9 toggles the whole control-input overlay on/off. Its two elements are
    // governed by the App Visual Settings rather than a key cycle: RC STICKS
    // (ALWAYS ON / AUTO) and MOUSE INDICATOR (AUTO / OFF) — both may show at
    // once. Drawn before the Brain early-return so it also shows while the
    // Ruby Brain authors the panels, and deliberately NOT gated on IsUIHidden.
    if (auto* PC = GetOwningPlayerController())
        if (PC->WasInputKeyJustPressed(born2flap::keybinds::Get(TEXT("ToggleMouseInd"))))
            bShowInputOverlay = !bShowInputOverlay;

    const bool bRcVisualizerAlwaysOn = Born2FlapGraphics::GetRcVisualizerAlwaysOn();
    const bool bMouseVisualizerAuto = Born2FlapGraphics::GetMouseVisualizerAuto();

    // MOUSE AUTO fade: the halo is lit only while the mouse stick actually
    // moves, then dissolves to nothing over a short idle window. The stick is
    // persistent (it never self-centres), so "activity" is a change between
    // frames rather than a non-zero deflection.
    const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
    const FVector2D MouseControl = Bird->GetMouseControl();
    if (!bMouseTrackInit)
    {
        bMouseTrackInit = true;
        LastMouseControl = MouseControl;
    }
    else if (!MouseControl.Equals(LastMouseControl, 0.0001f))
    {
        LastMouseMoveTime = static_cast<float>(Now);
        LastMouseControl = MouseControl;
    }
    const float MouseFade = FMath::Clamp(1.f - static_cast<float>(Now - LastMouseMoveTime) / 1.2f, 0.f, 1.f);

    const bool bRcOn = [&]()
    {
        const FBorn2FlapRcController* Rc = Bird->GetRcController();
        return Rc && Rc->IsEnabled() && Rc->IsConnected();
    }();

    if (bShowInputOverlay)
    {
        // RC STICKS: ALWAYS ON keeps them up even while steering with the
        // mouse; AUTO shows them only while a transmitter is connected.
        if (bRcVisualizerAlwaysOn || bRcOn)
            DrawInputSticks(*Bird);
        // MOUSE INDICATOR: AUTO fades the halo after mouse idle; OFF hides it.
        if (bMouseVisualizerAuto && MouseFade > 0.001f)
            DrawMouseIndicator(*Bird, MouseFade);
    }
    // FPS counter (F12): independent of the Brain path and F7 hide-UI, so the
    // frame-rate readout stays available while debugging the flight core.
    // Persisted so the menu/graphics option and the live key stay in sync.
    if (auto* FpsPC = GetOwningPlayerController())
        if (FpsPC->WasInputKeyJustPressed(born2flap::keybinds::Get(TEXT("ToggleFps"))))
        {
            bShowFps = !bShowFps;
            Born2FlapGraphics::SaveShowFps(bShowFps);
        }
    if (bShowFps)
    {
        const float Dt = GetWorld() ? FMath::Max(GetWorld()->GetDeltaSeconds(), 1e-3f) : 1.f / 60.f;
        SmoothedFps = FMath::Lerp(SmoothedFps, 1.f / Dt, 1.f - FMath::Exp(-Dt * 8.f));
        DrawText(FString::Printf(TEXT("FPS %4.0f"), SmoothedFps), FLinearColor(.72f, .95f, .72f),
                 Canvas->SizeX - 130.f, 20.f, GEngine->GetMediumFont(), 1.f);
    }
    // Brain path: the Ruby Brain authors every panel (cockpit / RC / channels /
    // radio / menu / poi / splash) — the imperative canvas stays dormant.
    if (auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        if (GM->IsBrainActive())
            return;
    if (Bird->IsFlightSettingsOpen()) return;
    auto* PC = GetOwningPlayerController();
    if (PC->WasInputKeyJustPressed(born2flap::keybinds::Get(TEXT("ToggleChannels")))) bShowChannels = !bShowChannels;
    if (Bird->IsUIHidden()) return;  // F7 (owned by FlightPawn) removes ALL UI
    const auto* Controller = Bird->GetRcController();
    if (Controller && Controller->IsPanelOpen()) { DrawRcPanel(*Controller); return; }
    if (FParse::Param(FCommandLine::Get(), TEXT("B2FRavenCapture"))) return;
    // The brand + telemetry + camera readouts (camera label, follow/zoom toasts)
    // belong to the Ruby Brain (cockpit.umghaml); the imperative canvas keeps
    // only the functional bits (RC panel, channels, race line, key hints).
    if (auto *Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()); Mode && Mode->IsNatureLevel())
    {
        const auto *Rc = Bird->GetRcController();
        if (Rc && Rc->IsPanelOpen()) { DrawRcPanel(*Rc); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("B2FRavenCapture"))) return;
        if (bShowChannels) DrawChannels(*Bird);
        return;
    }
    const FLinearColor Cream(.94f, .94f, .84f), Gold(1, .66f, .2f), Muted(.55f, .76f, .76f);
    if (auto *Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
    {
        FString RaceLine;
        if (Mode->IsNatureLevel())
            RaceLine = TEXT("WALDTAL  /  F4: Uebungsgelaende");
        else if (Mode->IsRaceComplete())
            RaceLine = FString::Printf(TEXT("%s  %.2fs  /  %s %.2fs"),
                                       *Born2Flap::I18n::T("race.complete"), Mode->GetRaceTime(),
                                       *Born2Flap::I18n::T("race.best"), Mode->GetBestLapTime());
        else
            RaceLine = FString::Printf(TEXT("GATES %d / %d   %.2fs   /  F4: Waldtal"),
                                       Mode->GetGatesPassed(), Mode->GetGateCount(), Mode->GetRaceTime());
        DrawText(RaceLine, Cream, Canvas->SizeX - 370, 36, GEngine->GetSmallFont(), 1.05f);
    }
    if (!CachedRacing.IsValid())
        CachedRacing = Cast<ABorn2FlapRacingManager>(
            UGameplayStatics::GetActorOfClass(GetWorld(), ABorn2FlapRacingManager::StaticClass()));
    if (auto *Racing = CachedRacing.Get())
    {
        DrawText(Racing->GetRacingStatus(), Gold, Canvas->SizeX - 370, 62, GEngine->GetSmallFont(), 1.05f);
        DrawText(Racing->IsSurpassingBest() ? TEXT("SCHATTEN UEBERHOLT — neue Bestmarke!")
                                            : Racing->GetBestLine(),
                 Racing->IsSurpassingBest() ? FLinearColor(1, .55f, .2f) : Cream, Canvas->SizeX - 370, 84,
                 GEngine->GetSmallFont(), 1.f);
    }
    const auto *Rc = Bird->GetRcController();
    if (Rc)
        DrawText(Rc->GetStatus(), Muted, 38, 263, GEngine->GetSmallFont(), 1.f);
    const float Y = Canvas->SizeY - 85;
    DrawRect(FLinearColor(.015f, .035f, .045f, .82f), 20, Y, Canvas->SizeX - 40, 65);
    DrawText(TEXT("SPACE launch   W throttle   CTRL+W low   SHIFT+W full   WHEEL fine   MOUSE + ARROWS/A/D steering   R reset"),
             Cream, 38, Y + 12, GEngine->GetSmallFont(), 1.05f);
    DrawText(TEXT("CLICK centres mouse   F6 bird/pilot   V 1st/3rd   K follow   MMB walk/look   F8 bird + controls   F2 channels   F3 RC   F4 level   F7 HUD   F9 input"),
             Muted, 38, Y + 38, GEngine->GetSmallFont(), 1.f);
    if (Rc && Rc->IsPanelOpen())
        DrawRcPanel(*Rc);
    if (bShowChannels) DrawChannels(*Bird);
}
void ABorn2FlapHUD::DrawMouseIndicator(const ABorn2FlapFlightPawn& Bird, float FadeAlpha)
{
    // Anchored below the centred bird but above the bottom hint bar / stick
    // gimbals, so the halo reads as a steering readout floating between the
    // bird and the on-screen controls instead of overlapping either.
    const float CX = Canvas->SizeX * 0.5f;
    // Moved well below the centred bird (0.68f used to overlap it) — the halo
    // now floats near the bottom third, above the bottom hint/stick gimbals.
    const float CY = Canvas->SizeY * 0.82f;
    const FVector2D Raw = Bird.GetMouseControl();
    const float Mag = FMath::Clamp(Raw.Size(), 0.f, 1.f);
    const FVector2D Input = Mag > 0.0001f ? Raw * (Mag / Raw.Size()) : FVector2D::ZeroVector;
    // AUTO fade: every pass below scales its alpha by FadeAlpha, so the whole
    // halo (dot, line, ring, label) dissolves together after mouse idle.
    const FLinearColor Line(0.42f, 0.85f, 0.9f, 0.55f * FadeAlpha);

    // Centre dot — layered passes read as a soft glow, not a hard 2×2 block.
    DrawRect(FLinearColor(Line.R, Line.G, Line.B, Line.A * 0.22f), CX - 3.f, CY - 3.f, 6.f, 6.f);
    DrawRect(FLinearColor(Line.R, Line.G, Line.B, Line.A * 0.6f), CX - 1.5f, CY - 1.5f, 3.f, 3.f);
    DrawRect(Line, CX - 0.5f, CY - 0.5f, 1.f, 1.f);

    // Direction line: three strokes (wide faint → mid → crisp thin) approximate
    // anti-aliasing. Its length encodes the input magnitude (0…fixed radius).
    const float Reach = 90.f;
    const float DX = Input.X * Reach;
    const float DY = Input.Y * Reach;
    DrawLine(CX, CY, CX + DX, CY + DY, FLinearColor(Line.R, Line.G, Line.B, Line.A * 0.16f), 5.f);
    DrawLine(CX, CY, CX + DX, CY + DY, FLinearColor(Line.R, Line.G, Line.B, Line.A * 0.5f), 2.4f);
    DrawLine(CX, CY, CX + DX, CY + DY, Line, 1.f);

    // The outer ring has a FIXED diameter; only the section's angular span
    // follows the inner line's length (a sliver at rest, nearly a full circle
    // at full deflection), and the whole halo's presence scales with the line
    // too — so the ring is always an echo of the input, never a hard frame.
    const float Radius = 90.f;
    const float HalfSpan = FMath::DegreesToRadians(FMath::Lerp(5.f, 160.f, Mag));
    const float Presence = 0.08f + 0.92f * Mag;
    const FLinearColor Ring(0.42f, 0.85f, 0.9f, 0.34f * Presence * FadeAlpha);
    const float TouchAngle = FMath::Atan2(Input.Y, Input.X);
    const int32 Segments = 128;
    for (int32 I = 0; I < Segments; ++I)
    {
        const float A0 = -HalfSpan + (2.f * HalfSpan * I) / Segments;
        const float A1 = -HalfSpan + (2.f * HalfSpan * (I + 1)) / Segments;
        // Cosine falloff sampled at both endpoints so the section dissolves to
        // nothing at its two ends (no hard clip, no visible joints).
        const float Alpha = 0.5f * (FMath::Cos(FMath::Clamp(A0 / HalfSpan, -1.f, 1.f) * HALF_PI)
                                  + FMath::Cos(FMath::Clamp(A1 / HalfSpan, -1.f, 1.f) * HALF_PI));
        const float X0 = CX + FMath::Cos(TouchAngle + A0) * Radius;
        const float Y0 = CY + FMath::Sin(TouchAngle + A0) * Radius;
        const float X1 = CX + FMath::Cos(TouchAngle + A1) * Radius;
        const float Y1 = CY + FMath::Sin(TouchAngle + A1) * Radius;
        // Two layered passes smooth the arc edges (Canvas lines are aliased).
        DrawLine(X0, Y0, X1, Y1, FLinearColor(Ring.R, Ring.G, Ring.B, Ring.A * Alpha * 0.32f), 2.2f);
        DrawLine(X0, Y0, X1, Y1, FLinearColor(Ring.R, Ring.G, Ring.B, Ring.A * Alpha), 0.8f);
    }
    DrawText(TEXT("MOUSE"), FLinearColor(Line.R, Line.G, Line.B, Line.A * (0.3f + 0.7f * Mag)),
              CX + 8.f, CY + 8.f, GEngine->GetSmallFont(), .7f);
}
void ABorn2FlapHUD::DrawInputSticks(const ABorn2FlapFlightPawn& Bird)
{
    // Two translucent transmitter gimbals pinned to the bottom of the screen —
    // a mirror of the pilot channels the flight core actually receives (RC
    // transmitter, keyboard, or the mobile twin-sticks). Left = throttle/yaw,
    // right = pitch/roll (Mode 2). Drawn by the RC ALWAYS / RC AUTO overlay
    // modes; MOUSE AUTO draws the halo instead, so the two never overlap.
    const FBorn2FlapRcController* Rc = Bird.GetRcController();
    const bool bHardware = Rc && Rc->IsEnabled() && Rc->IsConnected();
    const float Gas   = FMath::Clamp(Bird.GetEffort(), 0.f, 1.f);
    const FVector Sticks = Bird.GetRcSticks();
    const float Roll  = FMath::Clamp((float)Sticks.X, -1.f, 1.f);
    const float Pitch = FMath::Clamp((float)Sticks.Y, -1.f, 1.f);
    const float Yaw   = FMath::Clamp((float)Sticks.Z, -1.f, 1.f);

    const float Size   = 150.f;
    const float Gap    = 40.f;
    const float Bottom = Canvas->SizeY - 30.f;
    const float Top    = Bottom - Size;
    const float LeftCX  = Canvas->SizeX * 0.5f - Size - Gap * 0.5f;
    const float RightCX = Canvas->SizeX * 0.5f + Size + Gap * 0.5f;
    const FLinearColor Gold(0.95f, 0.72f, 0.30f);
    const FLinearColor Cyan(0.42f, 0.85f, 0.9f);

    auto Gimbal = [&](float CX, float StickX, float StickY, const FLinearColor& Tone,
                      const TCHAR* Vert, const TCHAR* Horiz)
    {
        const float X = CX - Size * 0.5f;
        const float Y = Top;
        const float CenterX = CX;
        const float CenterY = Top + Size * 0.5f;
        // Translucent bezel + hairline outline (never an opaque white block).
        DrawRect(FLinearColor(0.02f, 0.04f, 0.05f, 0.45f), X, Y, Size, Size);
        const FLinearColor EdgeCol(0.40f, 0.52f, 0.58f, 0.85f);
        DrawLine(X, Y, X + Size, Y, EdgeCol, 1.5f);
        DrawLine(X + Size, Y, X + Size, Y + Size, EdgeCol, 1.5f);
        DrawLine(X + Size, Y + Size, X, Y + Size, EdgeCol, 1.5f);
        DrawLine(X, Y + Size, X, Y, EdgeCol, 1.5f);
        // Crosshair.
        const float Reach = Size * 0.42f;
        const FLinearColor Hair(0.30f, 0.40f, 0.46f, 0.5f);
        DrawLine(CenterX - Reach, CenterY, CenterX + Reach, CenterY, Hair, 1.f);
        DrawLine(CenterX, CenterY - Reach, CenterX, CenterY + Reach, Hair, 1.f);
        // Shaft + knob (screen Y grows downward, so +Y stick deflects upward).
        const float Range = Size * 0.33f;
        const float KX = CenterX + FMath::Clamp(StickX, -1.f, 1.f) * Range;
        const float KY = CenterY - FMath::Clamp(StickY, -1.f, 1.f) * Range;
        DrawLine(CenterX, CenterY, KX, KY, Tone, 2.4f);
        DrawRect(FLinearColor(Tone.R, Tone.G, Tone.B, Tone.A * 0.35f), KX - 6.f, KY - 6.f, 12.f, 12.f);
        DrawRect(Tone, KX - 3.f, KY - 3.f, 6.f, 6.f);
        // Axis labels.
        DrawText(Vert,  Gold, CX - 16.f, Y - 20.f, GEngine->GetSmallFont(), 0.7f);
        DrawText(Horiz, FLinearColor(0.63f, 0.71f, 0.72f), CX - 14.f, Y + Size + 6.f, GEngine->GetSmallFont(), 0.7f);
    };

    Gimbal(LeftCX,  Yaw, Gas * 2.f - 1.f, Gold, TEXT("THROTTLE"), TEXT("YAW"));
    Gimbal(RightCX, Roll, Pitch,          Cyan, TEXT("PITCH"),    TEXT("ROLL"));
    DrawText(bHardware ? TEXT("RC") : TEXT("KEYS"), Cyan, Canvas->SizeX * 0.5f - 10.f, Bottom + 4.f, GEngine->GetSmallFont(), 0.7f);
}
void ABorn2FlapHUD::DrawChannels(const ABorn2FlapFlightPawn& Bird)
{
    // The channel monitor in the glass-cockpit language: hairline frame, amber
    // head bar, dim labels, centred tracks with a soft halo under the fill,
    // and steady (frame-rate independent, damped) readouts.
    const float X = Canvas->SizeX - 272.f, Y = 143.f, W = 240.f, H = 152.f;
    const FLinearColor Ivory(.93f, .91f, .81f), Muted(.66f, .73f, .71f), Amber(.88f, .63f, .31f), Teal(.42f, .85f, .9f);
    const FLinearColor InkCol(.012f, .022f, .020f, .62f);
    const auto* Rc = Bird.GetRcController();
    const bool Hardware = Rc && Rc->IsEnabled();

    // Glass panel: dark backing, hairline frame, amber head bar.
    DrawRect(InkCol, X, Y, W, H);
    DrawRect(FLinearColor(.6f, .7f, .65f, .10f), X, Y + 2, W, 1);
    DrawRect(Amber, X, Y, W, 2);
    DrawRect(FLinearColor(.6f, .7f, .65f, .07f), X, Y, H - 1, 1);
    DrawRect(FLinearColor(.6f, .7f, .65f, .07f), X + W - 1, Y, 1, H);

    // Header: accent tick + title, F2 key hint quiet on the right.
    DrawRect(Amber, X + 14, Y + 12, 3, 14);
    DrawText(FString::Printf(TEXT("CHANNELS / %s"), Hardware ? TEXT("RC") : TEXT("KEYS")),
             Ivory, X + 24, Y + 9, GEngine->GetSmallFont(), .95f);
    DrawText(TEXT("F2"), Muted, X + W - 28, Y + 9, GEngine->GetSmallFont(), .8f);

    const FVector Sticks = Bird.GetRcSticks();
    const float Targets[] = { Bird.GetEffort(), float(Sticks.Y), float(Sticks.Z), float(Sticks.X) };
    const TCHAR* Names[] = { TEXT("THR"), TEXT("PIT"), TEXT("YAW"), TEXT("ROLL") };

    // Frame-rate independent damping so the bars read steadily.
    const float Dt = GetWorld() ? GetWorld()->GetDeltaSeconds() : 1.f / 60.f;
    const float Blend = 1.f - FMath::Exp(-Dt * 9.f);

    const float TrackX = X + 56.f, TrackW = 96.f;
    for (int32 I = 0; I < 4; ++I)
    {
        ChannelDisplay[I] = FMath::Lerp(ChannelDisplay[I], Targets[I], Blend);
        const float Value = FMath::Clamp(ChannelDisplay[I], -1.f, 1.f);
        const float Row = Y + 34 + I * 23;
        const bool bBipolar = I > 0;
        const FLinearColor Fill = bBipolar ? Teal : Amber;

        // Label + dim track + centre tick for the bipolar channels.
        DrawText(Names[I], Muted, X + 14, Row - 2, GEngine->GetSmallFont(), .8f);
        DrawRect(FLinearColor(.5f, .6f, .55f, .10f), TrackX, Row + 4, TrackW, 3);
        const float Centre = bBipolar ? TrackX + TrackW * .5f : TrackX;
        const float End = bBipolar ? Centre + Value * TrackW * .5f : TrackX + Value * TrackW;
        DrawRect(FLinearColor(Fill.R, Fill.G, Fill.B, .20f), FMath::Min(Centre, End), Row + 2, FMath::Abs(End - Centre), 7);
        DrawRect(Fill, FMath::Min(Centre, End), Row + 4, FMath::Abs(End - Centre), 3);
        if (bBipolar)
            DrawRect(FLinearColor(Ivory.R, Ivory.G, Ivory.B, .5f), Centre, Row + 2, 1, 7);

        // Readout: sign quiet + digits bright (THR shows percent instead).
        if (I == 0)
        {
            DrawText(FString::Printf(TEXT("%.0f%%"), Value * 100.f), Ivory, X + 160, Row - 2,
                     GEngine->GetSmallFont(), .8f);
        }
        else
        {
            const FString Readout = FString::Printf(TEXT("%+.0f"), Value * 100.f);
            DrawText(Readout.Left(1), Muted, X + 160, Row - 2, GEngine->GetSmallFont(), .8f);
            DrawText(Readout.Mid(1), Ivory, X + 165, Row - 2, GEngine->GetSmallFont(), .8f);
        }
    }

    // Footer: hairline + throttle coupling + speed modifier.
    DrawRect(FLinearColor(.6f, .7f, .65f, .10f), X + 14, Y + 126, W - 28, 1);
    DrawText(FString::Printf(TEXT("THR %s    SPEED %3.0f%%"),
             Bird.IsThrottleCoupled() ? TEXT("COUPLED") : TEXT("INDEP"),
             Bird.GetSpeedModifier() * 100),
             Muted, X + 14, Y + 130, GEngine->GetSmallFont(), .72f);
}
void ABorn2FlapHUD::DrawRcPanel(const FBorn2FlapRcController &Rc)
{
    const float Width = FMath::Min(940.f, Canvas->SizeX - 40.f), X = (Canvas->SizeX - Width) * .5f;
    const float Y = FMath::Max(20.f, (Canvas->SizeY - 570.f) * .5f);
    const FLinearColor Cream(.94f, .94f, .87f), Accent(.55f, .82f, .64f), Muted(.63f, .71f, .72f);
    DrawRect(FLinearColor(0, 0, 0, .65f), 0, 0, Canvas->SizeX, Canvas->SizeY);
    DrawRect(FLinearColor(.025f, .048f, .045f, .98f), X, Y, Width, 570);
    DrawRect(Accent, X, Y, Width, 3);
    auto Text = [&](const FString &Line, float Dy, FLinearColor Colour = FLinearColor(.94f, .94f, .87f)) {
        DrawText(Line, Colour, X + 28, Y + Dy, GEngine->GetSmallFont(), 1.1f);
    };
    DrawText(TEXT("RC-SENDER VERBINDEN"), Cream, X + 28, Y + 22, GEngine->GetMediumFont(), 1.25f);
    Text(Rc.GetDeviceName() + (Rc.IsConnected() ? TEXT("  |  verbunden") : TEXT("  |  nicht verbunden")), 63, Accent);
    Text(Rc.GetStatus(), 90, Muted);
    Text(Rc.GetInstruction(), 128, Accent);
    Text(TEXT("Beim Zuordnen: alle anderen Knueppel neutral, Gas unten. Kalibrierung am Boden durchfuehren."), 155,
         Muted);
    Text(TEXT("LIVE-ACHSEN"), 192);
    for (int32 I = 0; I < 8; ++I)
    {
        const float Row = Y + 221 + I * 23;
        const bool Available = Rc.GetAvailableAxes()[I] && Rc.IsConnected();
        const float Value = Available ? FMath::Clamp(float(Rc.GetRawAxes()[I]), 0.f, 1.f) : 0;
        DrawText(FString::Printf(TEXT("%d"), I + 1), Muted, X + 30, Row, GEngine->GetSmallFont(), 1.f);
        DrawRect(FLinearColor(.12f, .18f, .17f), X + 60, Row + 3, 270, 12);
        DrawRect(Available ? Accent : Muted, X + 60, Row + 3, Value * 270, 12);
        DrawText(Available ? FString::Printf(TEXT("%3.0f%%"), Value * 100) : TEXT("--"), Cream, X + 344, Row,
                 GEngine->GetSmallFont(), 1.f);
    }
    for (int32 I = 0; I < 5; ++I)
        DrawText(Rc.GetMapping(I), Cream, X + Width * .52, Y + 223 + I * 37, GEngine->GetSmallFont(), 1.1f);
    Text(Rc.GetButtons(), 420, Muted);
    Text(Rc.Notice, 450, Accent);
    Text(TEXT("TAB Geraet   C Kalibrieren   ENTER Weiter   X Abbrechen   G RC/Tastatur   F3 Schliessen"), 493);
    Text(TEXT("Kanaele werden pro Geraet gespeichert. Nach Verbindungsabbruch Gas kurz auf Minimum."), 525, Muted);
}