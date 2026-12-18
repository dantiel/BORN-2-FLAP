// Born2FlapTouchControls.cpp — mobile action bar (THROW/POI/CAM/MENU/HIDE) +
// latched throttle lever, restored from the Deprecated native cockpit.

#include "UI/Born2FlapTouchControls.h"

#include "UI/Born2FlapUIRenderer.h"
#include "Flight/Born2FlapFlightPawn.h"
#include "Game/Born2FlapGameMode.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"

using namespace born2flap::ui;

// ---- compact wire-model builders ------------------------------------------
namespace {

FValue S(const char* v) { FValue x; x.kind = FValue::Kind::String; x.str = v; return x; }
FValue N(double v) { FValue x; x.kind = FValue::Kind::Number; x.num = v; return x; }
FValue A(std::initializer_list<double> Vals) { FValue x; x.kind = FValue::Kind::Array; for (double v : Vals) { FValue e; e.kind = FValue::Kind::Number; e.num = v; x.arr.push_back(e); } return x; }

FProps P(std::initializer_list<std::pair<const char*, FValue>> Items)
{
    FProps M;
    for (const auto& KV : Items) M[KV.first] = KV.second;
    return M;
}

FNode Nd(const char* Type, FProps Props = {}, std::vector<FNode> Children = {})
{
    FNode N_;
    N_.type = Type;
    N_.props = std::move(Props);
    N_.children = std::move(Children);
    return N_;
}

FOp UpdateProps(FPath Path, FProps Props)
{
    FOp O;
    O.op = EOp::UpdateProps;
    O.path = std::move(Path);
    O.props = std::move(Props);
    return O;
}

// Child path from the renderer root: {0, i} = root child 0 (the container) →
// its i-th child (the i-th button). BuildButtons/BuildThrottle mount a single
// top-level Overlay at [], so [0] is that Overlay's first child.
FPath Pth(std::initializer_list<int> I) { FPath Path{0}; Path.insert(Path.end(), I.begin(), I.end()); return Path; }

}  // namespace

ABorn2FlapTouchControls::ABorn2FlapTouchControls()
{
    PrimaryActorTick.bCanEverTick = true;
}

void ABorn2FlapTouchControls::BeginPlay()
{
    Super::BeginPlay();

    // Action bar floats above the sticks (z-order 10 > 0) at the top-right.
    ButtonRenderer = NewObject<UBorn2FlapUIRenderer>(this);
    ButtonRenderer->OnComponentAction.AddDynamic(this, &ABorn2FlapTouchControls::HandleComponentAction);
    ButtonRenderer->ViewportZOrder = 10;
    BuildButtons();

    // Throttle lever (bottom-zero, latched) floats above the virtual joysticks.
    ThrottleRenderer = NewObject<UBorn2FlapUIRenderer>(this);
    ThrottleRenderer->OnComponentAction.AddDynamic(this, &ABorn2FlapTouchControls::HandleComponentAction);
    ThrottleRenderer->ViewportZOrder = 10;
    BuildThrottle();
}

// Top-right floating action bar: THROW (hand-launch/handcatch), POI, CAM
// (perspective), MENU, HIDE (cinematic eye toggle). "visible" also marks the
// full-bleed Overlay SelfHitTestInvisible so its empty canvas slot never
// swallows touches meant for the virtual joysticks below.
void ABorn2FlapTouchControls::BuildButtons()
{
    if (!ButtonRenderer)
        return;

    const FVector4 Insets = UBorn2FlapUIRenderer::SafeAreaInsets();
    FNode Root = Nd("Overlay", P({ {"align", S("right")}, {"valign", S("top")}, {"margin", A({0.0, (double)Insets.Y, (double)Insets.Z, 0.0})}, {"visible", N(1)} }),
    {
        Nd("HorizontalBox", P({ {"spacing", N(8)} }),
        {
            Nd("IconButton", P({ {"icon", S("glyph:launch")}, {"label", S("THROW")}, {"action", S("flight.throw")}, {"tone", S("good")} })),
            Nd("IconButton", P({ {"icon", S("glyph:pin")},    {"label", S("POI")},   {"action", S("ui.poi")},        {"tone", S("info")} })),
            Nd("IconButton", P({ {"icon", S("glyph:camera")}, {"label", S("CAM")},   {"action", S("flight.perspective")}, {"tone", S("info")} })),
            Nd("IconButton", P({ {"icon", S("glyph:menu")},   {"label", S("MENU")},  {"action", S("ui.menu")},       {"tone", S("ghost")} })),
            Nd("IconButton", P({ {"icon", S("glyph:eye")},    {"action", S("ui.hide")}, {"tone", S("ghost")} })),
        }),
    });

    FOp Mount;
    Mount.op = EOp::CreateInstance;
    Mount.path = FPath();
    Mount.node = std::move(Root);

    TArray<FOp> Ops;
    Ops.Add(MoveTemp(Mount));
    ButtonRenderer->ApplyOps(MoveTemp(Ops));
}

void ABorn2FlapTouchControls::BuildThrottle()
{
    if (!ThrottleRenderer)
        return;

    int32 ThrottleSide = 0;
    if (CachedBird)
        ThrottleSide = CachedBird->GetMobileThrottleStick();
    const char* Align = (ThrottleSide == 1) ? "right" : "left";

    const FVector4 Insets = UBorn2FlapUIRenderer::SafeAreaInsets();
    const double LeftMargin  = ThrottleSide == 1 ? 0.0 : (double)Insets.X;
    const double RightMargin = ThrottleSide == 1 ? (double)Insets.Z : 0.0;

    FNode Root = Nd("Overlay", P({ {"align", S(Align)}, {"valign", S("bottom")},
        {"margin", A({LeftMargin, 0.0, RightMargin, (double)Insets.W})}, {"visible", N(1)} }),
    {
        Nd("SizeBox", P({ {"width", N(72)}, {"height", N(320)} }),
        {
            Nd("Throttle", P({ {"action", S("flight.throttle")}, {"value", N(0)} }))
        })
    });

    FOp Mount;
    Mount.op = EOp::CreateInstance;
    Mount.path = FPath();
    Mount.node = std::move(Root);

    TArray<FOp> Ops;
    Ops.Add(MoveTemp(Mount));
    ThrottleRenderer->ApplyOps(MoveTemp(Ops));
}

// The HIDE (eye) toggle collapses the action bar to a single tiny eye-off
// glyph; THROW/POI/CAM/MENU fold away, only the eye stays to bring the UI back.
void ABorn2FlapTouchControls::SyncButtons(bool bUIHidden)
{
    if (!ButtonRenderer)
        return;
    if (bUIHidden == bButtonsHidden)
        return;
    bButtonsHidden = bUIHidden;

    TArray<FOp> Ops;
    for (int32 i = 0; i < 4; ++i)
        Ops.Add(UpdateProps(Pth({i}), P({ {"visible", N(bUIHidden ? 0.0 : 1.0)} })));
    Ops.Add(UpdateProps(Pth({4}), P({ {"icon", S(bUIHidden ? "glyph:eyeoff" : "glyph:eye")} })));
    ButtonRenderer->ApplyOps(MoveTemp(Ops));

    if (ThrottleRenderer)
    {
        TArray<FOp> ThrottleOps;
        ThrottleOps.Add(UpdateProps(FPath(), P({ {"visible", N(bUIHidden ? 0.0 : 1.0)} })));
        ThrottleRenderer->ApplyOps(MoveTemp(ThrottleOps));
    }
}

// Collapse the whole action bar + throttle overlay while a menu surface is up.
// Distinct from the HIDE (eye) toggle: menu visibility is driven by the GameMode
// (frontend menu or in-level F10), not by the flight pawn's UI-hidden state.
void ABorn2FlapTouchControls::SyncMenuVisibility(bool bMenuUp)
{
    if (bMenuUp == bMenuHidden)
        return;
    bMenuHidden = bMenuUp;

    if (ButtonRenderer)
    {
        TArray<FOp> Ops;
        Ops.Add(UpdateProps(FPath(), P({ {"visible", N(bMenuUp ? 0.0 : 1.0)} })));
        ButtonRenderer->ApplyOps(MoveTemp(Ops));
    }
    if (ThrottleRenderer)
    {
        TArray<FOp> Ops;
        Ops.Add(UpdateProps(FPath(), P({ {"visible", N(bMenuUp ? 0.0 : 1.0)} })));
        ThrottleRenderer->ApplyOps(MoveTemp(Ops));
    }
}

void ABorn2FlapTouchControls::HandleComponentAction(const FString& Action, float Value, const FString& Text)
{
    if (!CachedBird)
    {
        if (APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
            CachedBird = Cast<ABorn2FlapFlightPawn>(PC->GetPawn());
    }

    if (Action == TEXT("flight.throw"))
    {
        UE_LOG(LogTemp, Log, TEXT("B2F TouchControls: flight.throw (bird=%d flying=%d)"),
            CachedBird ? 1 : 0, CachedBird ? (CachedBird->IsFlying() ? 1 : 0) : -1);
        if (CachedBird)
        {
            // In flight THROW becomes the handcatch trigger; on the ground it
            // keeps the hand-launch (same rule as the desktop SPACE key).
            if (CachedBird->IsFlying())
                CachedBird->TryHandcatch();
            else
                CachedBird->RequestHandLaunch();
        }
    }
    else if (Action == TEXT("flight.throttle"))
    {
        if (CachedBird)
        {
            LastThrottleSlider = Value;
            CachedBird->SetLatchedThrottle(Value);
        }
    }
    else if (Action == TEXT("ui.menu"))
    {
        if (ABorn2FlapGameMode* GM = GetWorld() ? Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()) : nullptr)
            GM->ShowMainMenu(true);
    }
    else if (Action == TEXT("ui.poi"))
    {
        if (CachedBird)
        {
            if (CachedBird->IsPoiOverlayOpen()) CachedBird->ClosePoiOverlay();
            else CachedBird->OpenPoiOverlay();
        }
    }
    else if (Action == TEXT("flight.perspective"))
    {
        if (CachedBird)
            CachedBird->CycleCamera();
    }
    else if (Action == TEXT("ui.hide"))
    {
        if (CachedBird)
        {
            if (CachedBird->IsPoiOverlayOpen())
                CachedBird->ClosePoiOverlay();
            CachedBird->ToggleUIHidden();
        }
    }
}

void ABorn2FlapTouchControls::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    // The renderer defers its viewport attachment until a local player exists
    // (CreateWidget bakes the owning player in). Re-drive it every tick — the
    // same way the splash does — so the action bar/throttle mount on the first
    // frame a player controller is live.
    if (ButtonRenderer)
        ButtonRenderer->EnsureAttached();
    if (ThrottleRenderer)
        ThrottleRenderer->EnsureAttached();

    // These flight affordances (THROW/POI/CAM/MENU/HIDE + throttle) must never
    // float above a menu surface (frontend menu or the in-level F10 menu) — the
    // menu is modal and owns the whole screen.
    // Look the flight pawn up before gating the action bar, so its overlay state
    // can contribute to the modal-surface decision below.
    if (!CachedBird)
    {
        if (APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
            CachedBird = Cast<ABorn2FlapFlightPawn>(PC->GetPawn());
    }

    const ABorn2FlapGameMode* GM = GetWorld() ? Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
    const bool bModalUp = (GM && (GM->IsMenuMode() || GM->IsMenuOpen()))
        || (CachedBird && (CachedBird->IsPoiOverlayOpen() || CachedBird->IsFlightSettingsOpen() || CachedBird->IsMapViewOpen()));
    SyncMenuVisibility(bModalUp);

    // Hide the engine's virtual joysticks while a modal surface (menu / POI /
    // map / settings) is up, so its buttons sit on top and stay tappable instead
    // of being swallowed by the thumbsticks. The Brain renderer is mounted BELOW
    // the sticks (ViewportZOrder -20) on mobile, so this is what actually frees
    // the POI / map overlay buttons.
    const bool bWantJoysticks = !bModalUp;
    if (bWantJoysticks != bJoysticksVisible)
    {
        bJoysticksVisible = bWantJoysticks;
        if (APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
            PC->SetVirtualJoystickVisibility(bWantJoysticks);
    }

    if (!CachedBird)
        return;

    // Sync an external throttle reset (ResetFlight zeroes the latch) back onto
    // the lever so it returns to the bottom instead of parking mid-throw.
    if (ThrottleRenderer && CachedBird->GetLatchedThrottle() != LastThrottleSlider)
    {
        LastThrottleSlider = CachedBird->GetLatchedThrottle();
        TArray<FOp> ThrottleOps;
        ThrottleOps.Add(UpdateProps(FPath{0, 0}, P({ {"value", N(LastThrottleSlider)} })));
        ThrottleRenderer->ApplyOps(MoveTemp(ThrottleOps));
    }

    SyncButtons(CachedBird->IsUIHidden());
}