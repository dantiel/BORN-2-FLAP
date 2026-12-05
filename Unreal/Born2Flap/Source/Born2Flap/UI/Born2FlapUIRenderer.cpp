// Born2FlapUIRenderer.cpp — the UMG host implementation with a semantic
// component layer. Raw primitives (Overlay/VBox/HBox/TextBlock/…) plus a set
// of pre-styled composite widgets (Panel/Value/Stat/Gauge/Banner/Button/
// Slider/Divider) so the Ruby Brain speaks semantically and never styles.

#include "UI/Born2FlapUIRenderer.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Overlay.h"
#include "Components/VerticalBox.h"
#include "Components/HorizontalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/OverlaySlot.h"
#include "Components/Border.h"
#include "Components/BackgroundBlur.h"
#include "Components/TextBlock.h"
#include "Components/Button.h"
#include "Components/Slider.h"
#include "Components/InputKeySelector.h"
#include "Input/Born2FlapKeybinds.h"
#include "Components/ProgressBar.h"
#include "Components/Image.h"
#include "Components/Spacer.h"
#include "Components/EditableTextBox.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/ScaleBox.h"
#include "Components/RetainerBox.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UI/Born2FlapWindArrow.h"
#include "UI/Born2FlapStick.h"
#include "UI/Born2FlapSparkline.h"
#include "Framework/Application/SlateApplication.h"

using namespace born2flap::ui;

// Safe-area insets (notch / camera cutout / home indicator) in viewport
// pixels, with a minimum breathing room so edge-anchored HUD content never sits
// under the rounded corners. On iOS the TitleSafePaddingSize carries the true
// insets (already scaled to physical pixels by the platform); elsewhere it
// stays at the minimum so the layout still breathes on square screens.
FVector4 UBorn2FlapUIRenderer::SafeAreaInsets()
{
    constexpr float Min = 16.f;
    FVector4 Insets(Min, Min, Min, Min);
    if (FSlateApplication::IsInitialized())
    {
        FDisplayMetrics Metrics;
        FSlateApplication::Get().GetDisplayMetrics(Metrics);
        Insets = Metrics.TitleSafePaddingSize;
    }
    Insets.X = FMath::Max(Insets.X, Min);
    Insets.Y = FMath::Max(Insets.Y, Min);
    Insets.Z = FMath::Max(Insets.Z, Min);
    Insets.W = FMath::Max(Insets.W, Min);
    return Insets;
}

// ---- file-local prop helpers ----------------------------------------------
namespace {

FString Str(const FValue& V) { return FString(UTF8_TO_TCHAR(V.AsString().c_str())); }
float Num(const FValue& V, float D) { return (float)V.AsNumber(D); }
bool VisibleValue(const FValue& V) { return V.kind == FValue::Kind::Number ? V.AsNumber() != 0 : V.AsBool(true); }
FString FormatNum(const FValue& V) { return FString::SanitizeFloat((float)V.AsNumber(0.0)); }

// Stat/Gauge readout: an explicit `format`/`decimals` prop wins, otherwise a
// single meaningful decimal (the cockpit never wants `%f`'s six-digit noise).
FString FormatValue(const FValue& V, const FProps& Props)
{
    int32 Decimals = 1;
    if (Props.count("decimals"))
        Decimals = FMath::Clamp((int32)Num(Props.at("decimals"), 1), 0, 6);
    else if (Props.count("format"))
    {
        const FString F = Str(Props.at("format"));
        if (F == TEXT("int")) Decimals = 0;
        else if (F.Len() == 2 && F[0] == 'f' && F[1] >= '0' && F[1] <= '9') Decimals = F[1] - '0';
    }
    // `signed` keeps the sign in the readout (e.g. "+0.4"); the Stat composite
    // splits it off into its own quiet, colour-coded glyph.
    if (Props.count("signed") && Props.at("signed").AsBool(false))
        return FString::Printf(TEXT("%+.*f"), Decimals, V.AsNumber(0.0));
    return FString::Printf(TEXT("%.*f"), Decimals, V.AsNumber(0.0));
}

// size prop: a numeric px value wins, otherwise a size token (xs..xxl).
float SizeOrNum(const FValue& V, float D)
{
    // Numeric px values ride the same global UI scale as the size tokens so a
    // "size: 18" prop scales proportionally with "size: m" on mobile.
    if (V.kind == FValue::Kind::Number) return theme::Scale((float)V.AsNumber(D));
    return theme::SizePx(Str(V), D);
}

FMargin ParseMargin(const FValue& V)
{
    // Margins/padding are part of the "relative to screen size" contract too.
    if (V.kind == FValue::Kind::Array && V.arr.size() == 4)
        return FMargin(theme::Scale((float)Num(V.arr[0], 0)), theme::Scale((float)Num(V.arr[1], 0)),
                       theme::Scale((float)Num(V.arr[2], 0)), theme::Scale((float)Num(V.arr[3], 0)));
    if (V.kind == FValue::Kind::Array && V.arr.size() == 2)
        return FMargin(theme::Scale((float)Num(V.arr[0], 0)), theme::Scale((float)Num(V.arr[1], 0)));
    return FMargin(theme::Scale((float)Num(V, 10.0)));
}

// A window-size prop (SizeBox width/height) rides the global UI scale so a
// panel grows with the font size, but is clamped to the viewport (minus the
// safe-area insets) so an explicit size never overflows the screen. The big
// modals are additionally ScaleToFit by the Brain's `fit()` ScaleBox; this
// keeps every explicit SizeBox inside bounds regardless.
float ClampedWindowSize(float V, bool bWidth)
{
    const float Scaled = theme::Scale(V);
    if (FSlateApplication::IsInitialized())
    {
        FDisplayMetrics Metrics;
        FSlateApplication::Get().GetDisplayMetrics(Metrics);
        const FVector4 Insets = UBorn2FlapUIRenderer::SafeAreaInsets();
        const float Max = bWidth
            ? (Metrics.PrimaryDisplayWidth  > 0.f ? Metrics.PrimaryDisplayWidth  : 1920.f) - (Insets.X + Insets.Z)
            : (Metrics.PrimaryDisplayHeight > 0.f ? Metrics.PrimaryDisplayHeight : 1080.f) - (Insets.Y + Insets.W);
        return FMath::Min(Scaled, FMath::Max(0.f, Max));
    }
    return Scaled;
}

// A composite's own `margin` prop reserves space in its PARENT slot (outer
// spacing) — distinct from `padding` (inner inset). Applied after the parent
// container's layout so an explicit node margin wins over sibling spacing.
void ApplyChildMargin(UWidget* Child)
{
    UBorn2FlapComposite* C = Cast<UBorn2FlapComposite>(Child);
    if (!C || !C->bHasMargin || !Child->Slot)
        return;
    const FMargin M = C->Margin;
    if (UVerticalBoxSlot* VSlot = Cast<UVerticalBoxSlot>(Child->Slot))
        VSlot->SetPadding(M);
    else if (UHorizontalBoxSlot* HSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
        HSlot->SetPadding(M);
    else if (UOverlaySlot* OSlot = Cast<UOverlaySlot>(Child->Slot))
        OSlot->SetPadding(M);
    else if (UScrollBoxSlot* SBSlot = Cast<UScrollBoxSlot>(Child->Slot))
        SBSlot->SetPadding(M);
    else if (UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Child->Slot))
        CanvasSlot->SetOffsets(M);
}

EHorizontalAlignment ParseHAlign(const FValue& V)
{
    const FString S = Str(V);
    if (S == TEXT("left"))   return HAlign_Left;
    if (S == TEXT("center")) return HAlign_Center;
    if (S == TEXT("right"))  return HAlign_Right;
    return HAlign_Fill;
}

EVerticalAlignment ParseVAlign(const FValue& V)
{
    const FString S = Str(V);
    if (S == TEXT("top"))    return VAlign_Top;
    if (S == TEXT("center")) return VAlign_Center;
    if (S == TEXT("bottom")) return VAlign_Bottom;
    return VAlign_Fill;
}

ETextJustify::Type ParseJustify(const FValue& V)
{
    const FString S = Str(V);
    if (S == TEXT("center")) return ETextJustify::Center;
    if (S == TEXT("right"))  return ETextJustify::Right;
    return ETextJustify::Left;
}

// Set text + collapse-when-empty (a readout with no value disappears).
void SetText(UTextBlock* T, const FValue& V)
{
    if (!T) return;
    const FString S = Str(V);
    T->SetText(FText::FromString(S));
    T->SetVisibility(S.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
}

// Typography (size/weight/align/wrap) — tone color is applied by the caller.
void StyleText(UTextBlock* T, const FProps& Props)
{
    if (!T) return;
    FSlateFontInfo F = T->GetFont();
    float Size = F.Size;
    bool bBold = (F.TypefaceFontName == FName("Bold"));
    if (Props.count("size"))   Size  = SizeOrNum(Props.at("size"), Size);
    if (Props.count("weight")) bBold = (Str(Props.at("weight")) == TEXT("bold"));
    T->SetFont(theme::FontPx(Size, bBold));
    if (Props.count("align")) T->SetJustification(ParseJustify(Props.at("align")));
    if (Props.count("wrap"))  T->SetAutoWrapText(Props.at("wrap").AsBool(false));
}

FString ToneOf(const FProps& Props)
{
    auto it = Props.find("tone");
    return it == Props.end() ? FString() : Str(it->second);
}

// The TOP "safe-area bar" band, normalized to the primary display height. Used
// as the default progressive-blur top edge so the dissolve respects the notch /
// title-safe inset and tucks under the panel header + tabs (opaque overlays).
float AutoSafeAreaEdge()
{
    float Edge = 0.10f;
    if (FSlateApplication::IsInitialized())
    {
        FDisplayMetrics Metrics;
        FSlateApplication::Get().GetDisplayMetrics(Metrics);
        const float H = Metrics.PrimaryDisplayHeight > 0.f ? Metrics.PrimaryDisplayHeight : 1080.f;
        const float Inset = Metrics.TitleSafePaddingSize.Y;
        if (Inset > 0.f)
            Edge = FMath::Clamp(Inset / H, 0.02f, 0.5f);
    }
    // Extend the dissolve band slightly PAST the safe-area inset so a visible
    // frosted band shows just below the header/tabs — otherwise the blur hides
    // entirely behind the opaque overlays and cannot be perceived.
    return FMath::Clamp(Edge + 0.07f, 0.02f, 0.5f);
}

// The BOTTOM dissolve band. There is no bottom safe-area (home indicator) on
// desktop — only a small floating footer button — so keep it small instead of
// mirroring the top band. The dissolve then hugs the panel's bottom edge.
float AutoSafeAreaBottomEdge()
{
    return 0.05f;
}

// Does a widget (or any descendant) contain a scrollable region? A ScrollBlur
// composite is often wrapped in an Overlay (so tabs/footers float above it),
// and that Overlay — not the ScrollBlur itself — becomes the linear-box child.
// Without this, the wrapper reports the ScrollBox's full content height and the
// panel overflows instead of scrolling.
static bool ContainsScrollable(UWidget* W)
{
    if (!W)
        return false;
    if (Cast<UScrollBox>(W))
        return true;
    if (UBorn2FlapComposite* C = Cast<UBorn2FlapComposite>(W))
        if (C->SemanticType == TEXT("ScrollBlur"))
            return true;
    if (UPanelWidget* P = Cast<UPanelWidget>(W))
        for (int32 i = 0; i < P->GetChildrenCount(); ++i)
            if (ContainsScrollable(P->GetChildAt(i)))
                return true;
    return false;
}

// ---- semantic value formatting (the "prowess" of numeric components) ------
// A component knows how to *read* its own value: decimals are inferred from
// the step size unless an explicit `format` token ("int", "f1"…"f4") is given.
// This is semantic formatting (how the value means something), not styling —
// no fonts or colors are involved.

int32 DecimalsForStep(double Step)
{
    Step = FMath::Abs(Step);
    if (Step <= 0.0) return 2;
    int32 D = 0;
    while (Step < 1.0 - 1e-9 && D < 6) { Step *= 10.0; ++D; }
    return D;
}

int32 DecimalsFor(const FProps& Props, double Step)
{
    auto it = Props.find("format");
    if (it != Props.end())
    {
        const FString F = Str(it->second);
        if (F == TEXT("int")) return 0;
        if (F.Len() == 2 && F[0] == 'f' && F[1] >= '0' && F[1] <= '9')
            return F[1] - '0';
    }
    if(Props.count("decimals")) return FMath::Clamp((int32)Num(Props.at("decimals"),2),0,6);
    return DecimalsForStep(Step);
}

FString Readout(double Value, int32 Decimals, const FString& Unit)
{
    FString S = FString::Printf(TEXT("%.*f"),Decimals,Value);
    if (!Unit.IsEmpty()) S += TEXT(" ")+Unit;
    return S;
}

FSlateBrush ArtBrush(const TCHAR* Name, FVector2D Size, FMargin Margin = FMargin(0));
void ArtButton(UButton* Button, bool Selected = false, bool Tab = false);
void WeatherButton(UButton* Button, bool Selected)
{
    FButtonStyle Style;
    Style.Normal=FSlateRoundedBoxBrush(FLinearColor::Transparent,0.f);
    Style.Hovered=Style.Normal;
    Style.Pressed=Style.Hovered;
    Style.NormalPadding=Style.PressedPadding=FMargin(3);
    Button->SetStyle(Style);Button->SetBackgroundColor(FLinearColor::White);
    if(auto* Badge=Cast<UImage>(Button->GetContent()))
        Badge->SetColorAndOpacity(Selected ? FLinearColor::White : FLinearColor(.35f,.35f,.35f,.6f));
}

UBorn2FlapComposite* NewComposite(UObject* Outer, const FString& Type)
{
    UBorn2FlapComposite* C = NewObject<UBorn2FlapComposite>(Outer);
    C->SemanticType = Type;
    C->SetBrush(FSlateRoundedBoxBrush(theme::BG(), theme::Radius()));
    C->SetBrush(FSlateRoundedBoxBrush(FLinearColor::Transparent, 6.f));
    C->SetPadding(FMargin(10.f));
    return C;
}

// Textures referenced by the `texture` prop on Image widgets. SetBrushFromTexture
// stores the UObject in a plain (non-UPROPERTY) TObjectPtr — it does NOT root the
// texture (the same GC disease as the Slate-brush crash). A program-lifetime cache
// keeps each imported texture alive so a GC pass cannot collect it behind the brush.
TMap<FString, TStrongObjectPtr<UTexture2D>> GTextureCache;

UTexture2D* GetOrLoadTexture(const FString& Path)
{
    if (TStrongObjectPtr<UTexture2D>* Cached = GTextureCache.Find(Path))
        return Cached->Get();
    UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, *Path);
    if (IsValid(Tex))
    {
        GTextureCache.Add(Path, TStrongObjectPtr<UTexture2D>(Tex));
        UE_LOG(LogTemp, Display, TEXT("Born2FlapUIRenderer: loaded texture %s"), *Path);
        return Tex;
    }
    UE_LOG(LogTemp, Warning, TEXT("Born2FlapUIRenderer: FAILED to load texture %s"), *Path);
    return nullptr;
}

FSlateBrush ArtBrush(const TCHAR* Name, FVector2D Size, FMargin Margin)
{
    FSlateBrush Brush;
    Brush.SetResourceObject(GetOrLoadTexture(FString::Printf(TEXT("/Game/UI/Elements/%s.%s"),Name,Name)));
    Brush.ImageSize = Size;
    Brush.Margin = Margin;
    Brush.DrawAs = Margin == FMargin(0) ? ESlateBrushDrawType::Image : ESlateBrushDrawType::Box;
    Brush.TintColor = FLinearColor::White;
    if (FCString::Strcmp(Name,TEXT("Panel")) == 0)
        Brush.TintColor = FLinearColor(.22f,.28f,.32f,1.f);
    else if (FCString::Strcmp(Name,TEXT("Banner")) == 0)
        Brush.TintColor = FLinearColor(.35f,.39f,.4f,1.f);
    return Brush;
}

// ---- procedural glyph icons -----------------------------------------------
// Flat monochrome icons rasterised into a transient 64×64 RGBA texture so the
// mobile action bar can ship real icons without extra art. Glyphs are white on
// transparent; the button tints them via UImage::SetColorAndOpacity.
namespace {
constexpr int32 kGlyphSize = 64;

float SdCircle(FVector2D P, FVector2D C, float R) { return (P - C).Size() - R; }
float SdBox(FVector2D P, FVector2D C, FVector2D Half)
{
    const FVector2D D = (P - C).GetAbs() - Half;
    return FVector2D(FMath::Max(D.X, 0.f), FMath::Max(D.Y, 0.f)).Size() + FMath::Min(FMath::Max(D.X, D.Y), 0.f);
}
float SdSegment(FVector2D P, FVector2D A, FVector2D B)
{
    const FVector2D Pa = P - A, Ba = B - A;
    const float H = FMath::Clamp(FVector2D::DotProduct(Pa, Ba) / FMath::Max(1e-4f, FVector2D::DotProduct(Ba, Ba)), 0.f, 1.f);
    return (Pa - Ba * H).Size();
}
// Winding-agnostic triangle signed distance (negative = inside).
float SdTriangle(FVector2D P, FVector2D A, FVector2D B, FVector2D C)
{
    float E1 = FVector2D::CrossProduct(B - A, P - A);
    float E2 = FVector2D::CrossProduct(C - B, P - B);
    float E3 = FVector2D::CrossProduct(A - C, P - C);
    const float Sign = (FVector2D::CrossProduct(B - A, C - A) < 0.f) ? -1.f : 1.f;
    E1 *= Sign; E2 *= Sign; E3 *= Sign;
    return -FMath::Min3(E1 / (B - A).Size(), E2 / (C - B).Size(), E3 / (A - C).Size());
}
// Anti-aliased coverage from a signed distance (negative = inside).
float Cov(float D) { return FMath::Clamp(0.5f - D, 0.f, 1.f); }

void Stamp(TArray<uint8>& Buf, int32 X, int32 Y, float A)
{
    if (X < 0 || Y < 0 || X >= kGlyphSize || Y >= kGlyphSize) return;
    const int32 I = (Y * kGlyphSize + X) * 4;
    const float Alpha = FMath::Clamp(A, 0.f, 1.f);
    const float Prev = (float)Buf[I + 3] / 255.f;
    Buf[I + 0] = Buf[I + 1] = Buf[I + 2] = 255;               // white
    Buf[I + 3] = (uint8)(FMath::Max(Prev, Alpha) * 255.f);
}

TArray<uint8> RenderGlyph(const FString& Name)
{
    TArray<uint8> Buf;
    Buf.SetNumZeroed(kGlyphSize * kGlyphSize * 4);
    const auto P = [](int32 X, int32 Y) { return FVector2D((float)X + 0.5f, (float)Y + 0.5f); };
    for (int32 Y = 0; Y < kGlyphSize; ++Y)
    {
        for (int32 X = 0; X < kGlyphSize; ++X)
        {
            const FVector2D Q = P(X, Y);
            float D = 1e6f;   // default: fully outside
            if (Name == TEXT("launch"))
            {
                D = FMath::Min(D, SdTriangle(Q, P(32, 8), P(46, 30), P(18, 30)));  // arrow head
                D = FMath::Min(D, SdBox(Q, P(32, 40), FVector2D(6, 10)));          // shaft
            }
            else if (Name == TEXT("menu"))
            {
                D = FMath::Min(D, SdBox(Q, P(32, 18), FVector2D(16, 3)));
                D = FMath::Min(D, SdBox(Q, P(32, 32), FVector2D(16, 3)));
                D = FMath::Min(D, SdBox(Q, P(32, 46), FVector2D(16, 3)));
            }
            else if (Name == TEXT("eye"))
            {
                D = FMath::Min(D, FMath::Abs(SdCircle(Q, P(32, 32), 15)) - 3.f);  // lid ring
                D = FMath::Min(D, SdCircle(Q, P(32, 32), 5.5f));                  // pupil
            }
            else if (Name == TEXT("eyeoff"))
            {
                D = FMath::Min(D, FMath::Abs(SdCircle(Q, P(32, 32), 15)) - 3.f);
                D = FMath::Min(D, SdCircle(Q, P(32, 32), 5.5f));
                D = FMath::Min(D, SdSegment(Q, P(12, 12), P(52, 52)) - 3.f);      // slash
            }
            else if (Name == TEXT("pin"))
            {
                D = FMath::Min(D, SdCircle(Q, P(32, 24), 13.f));                  // head
                D = FMath::Min(D, SdTriangle(Q, P(24, 28), P(40, 28), P(32, 54))); // tail
            }
            else if (Name == TEXT("camera"))
            {
                D = FMath::Min(D, SdBox(Q, P(32, 34), FVector2D(21, 14)));            // body
                D = FMath::Min(D, FMath::Abs(SdCircle(Q, P(32, 34), 7.5f)) - 2.5f);   // lens
                D = FMath::Min(D, SdBox(Q, P(26, 20), FVector2D(6, 4)));              // bump
            }
            else if (Name == TEXT("radio"))
            {
                D = FMath::Min(D, SdBox(Q, P(20, 32), FVector2D(6, 12)));            // cabinet
                D = FMath::Min(D, SdTriangle(Q, P(26, 20), P(26, 44), P(38, 32)));   // cone
                D = FMath::Min(D, FMath::Abs(SdCircle(Q, P(44, 32), 6.f)) - 2.5f);   // wave
            }
            else if (Name == TEXT("radiooff"))
            {
                D = FMath::Min(D, SdBox(Q, P(20, 32), FVector2D(6, 12)));
                D = FMath::Min(D, SdTriangle(Q, P(26, 20), P(26, 44), P(38, 32)));
                D = FMath::Min(D, FMath::Abs(SdCircle(Q, P(44, 32), 6.f)) - 2.5f);
                D = FMath::Min(D, SdSegment(Q, P(44, 12), P(44, 52)) - 3.f);        // slash
            }
            Stamp(Buf, X, Y, Cov(D));
        }
    }
    return Buf;
}

TMap<FString, TStrongObjectPtr<UTexture2D>> GGlyphCache;

UTexture2D* GetOrCreateGlyphTexture(const FString& Name)
{
    if (TStrongObjectPtr<UTexture2D>* Cached = GGlyphCache.Find(Name))
        return Cached->Get();
    const TArray<uint8> Pixels = RenderGlyph(Name);
    UTexture2D* Tex = UTexture2D::CreateTransient(kGlyphSize, kGlyphSize, PF_B8G8R8A8);
    if (Tex && Tex->GetPlatformData() && Tex->GetPlatformData()->Mips.Num() > 0)
    {
        void* Data = Tex->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num());
        Tex->GetPlatformData()->Mips[0].BulkData.Unlock();
        Tex->UpdateResource();
    }
    GGlyphCache.Add(Name, TStrongObjectPtr<UTexture2D>(Tex));
    return Tex;
}

// Resolve an `icon` prop: "glyph:<name>" → procedural glyph, a "/"-containing
// string → full asset path, otherwise a bare name under /Game/UI/Elements/.
UTexture2D* ResolveIcon(const FString& Icon)
{
    if (Icon.IsEmpty()) return nullptr;
    if (Icon.StartsWith(TEXT("glyph:"))) return GetOrCreateGlyphTexture(Icon.Mid(6));
    if (Icon.Contains(TEXT("/"))) return GetOrLoadTexture(Icon);
    return GetOrLoadTexture(FString::Printf(TEXT("/Game/UI/Elements/%s.%s"), *Icon, *Icon));
}
}  // namespace

void ArtButton(UButton* Button, bool Selected, bool Tab)
{
    if (!Button) return;
    FButtonStyle Style = Button->GetStyle();
    const FVector2D Size(Tab ? 165 : 365, Tab ? 38 : 44);
    const FMargin Slice(Tab ? .15f : .08f,.35f);
    const FLinearColor Gold(.52f,.40f,.22f,.7f);
    Style.Normal = FSlateRoundedBoxBrush(Selected ? FLinearColor(.22f,.055f,.035f,.88f) : FLinearColor(.025f,.045f,.055f,.5f),4.f,Gold,1.f);
    Style.Hovered = FSlateRoundedBoxBrush(FLinearColor(.13f,.17f,.18f,.94f),4.f,FLinearColor(.85f,.67f,.37f,1.f),1.f);
    Style.Pressed = FSlateRoundedBoxBrush(FLinearColor(.3f,.065f,.04f,.96f),4.f,Gold,1.f);
    Style.Disabled = Style.Normal;
    Style.Disabled.TintColor = FLinearColor(.5f,.5f,.5f,.65f);
    Style.NormalForeground = theme::FG();
    Style.HoveredForeground = theme::FG();
    Style.PressedForeground = theme::FG();
    Style.NormalPadding = FMargin(Tab ? 14 : 24,8);
    Style.PressedPadding = FMargin(Tab ? 14 : 24,9,Tab ? 14 : 24,7);
    Button->SetStyle(Style);
    Button->SetBackgroundColor(FLinearColor::White);
    if (auto* Label = Cast<UTextBlock>(Button->GetContent()))
        Label->SetColorAndOpacity(FSlateColor::UseForeground());
}

// A segmented-control cell: neighbours are connected (no gaps) inside one
// shared track. The active cell fills with the accent tone; the rest stay
// transparent so the track reads through. Only the first/last cells round
// their outer corners, so the whole reads as a single pill.
void ArtSegment(UButton* Button, bool Selected, int32 Index, int32 Count)
{
    if (!Button) return;
    const float R = 6.f;
    const bool First = (Index == 0);
    const bool Last  = (Index == Count - 1);
    // FVector4 radii order: (TopLeft, TopRight, BottomRight, BottomLeft).
    const FVector4 Radii(First ? R : 0.f, Last ? R : 0.f, Last ? R : 0.f, First ? R : 0.f);

    FButtonStyle Style;
    Style.Normal    = FSlateRoundedBoxBrush(Selected ? FLinearColor(.22f,.055f,.035f,.5f) : FLinearColor::Transparent, Radii);
    Style.Hovered   = FSlateRoundedBoxBrush(Selected ? FLinearColor(.3f,.065f,.04f,.62f) : FLinearColor(.13f,.17f,.18f,.28f), Radii);
    Style.Pressed   = FSlateRoundedBoxBrush(FLinearColor(.35f,.075f,.045f,.9f), Radii);
    Style.Disabled  = Style.Normal;
    Style.Disabled.TintColor = FLinearColor(.5f,.5f,.5f,.65f);
    Style.NormalForeground = Style.HoveredForeground = Style.PressedForeground = theme::FG();
    Style.NormalPadding = Style.PressedPadding = FMargin(20.f, 13.f);
    Button->SetStyle(Style);
    Button->SetBackgroundColor(FLinearColor::White);
    if (auto* Label = Cast<UTextBlock>(Button->GetContent()))
        Label->SetColorAndOpacity(Selected ? FSlateColor(FLinearColor::White) : FSlateColor(theme::FG_DIM()));
}

// A text-only menu button: transparent in its resting state, but on hover the
// accent fills in behind the label — the "active button background" of the
// vertical main menu. The selected variant keeps the accent fill persistent.
void ArtGhostButton(UButton* Button, bool Selected)
{
    if (!Button) return;
    // Gold/cream from the vertical-main-menu sprites: border gold ~(144,112,80),
    // highlight cream ~(240,216,180). The button rests TRANSPARENT (text only);
    // only HOVER fills with the sprite's gold "active button background". The
    // active page is shown by a gold text tint, not a persistent background.
    const FLinearColor Hover(0.55f, 0.43f, 0.31f, 0.82f);       // warm gold fill
    const FLinearColor Pressed(0.62f, 0.49f, 0.36f, 0.92f);
    const FLinearColor ActiveText(0.86f, 0.70f, 0.52f, 1.0f);   // cream text tint

    FButtonStyle Style;
    Style.Normal    = FSlateRoundedBoxBrush(FLinearColor::Transparent, 3.f);
    Style.Hovered   = FSlateRoundedBoxBrush(Hover, 3.f);
    Style.Pressed   = FSlateRoundedBoxBrush(Pressed, 3.f);
    Style.Disabled  = Style.Normal;
    Style.Disabled.TintColor = FLinearColor(.5f,.5f,.5f,.65f);
    const FLinearColor FG = Selected ? ActiveText : theme::FG();
    Style.NormalForeground = Style.HoveredForeground = Style.PressedForeground = FG;
    Style.NormalPadding = Style.PressedPadding = FMargin(18.f, 11.f);
    Button->SetStyle(Style);
    Button->SetBackgroundColor(FLinearColor::White);
    if (auto* Label = Cast<UTextBlock>(Button->GetContent()))
        Label->SetColorAndOpacity(FSlateColor::UseForeground());
}

// Compact square-ish action button for the mobile icon bar: rounded, bordered,
// with the same gold accent as the cockpit panels.
void ArtIconButton(UButton* Button, const FLinearColor& Fill)
{
    if (!Button) return;
    const FLinearColor Gold(.52f, .40f, .22f, .7f);
    // Tint the chip with the tone's hue so each action button reads in its own
    // colour (good=green, info=blue, …) instead of the old uniform dark glass.
    const FLinearColor Base(Fill.R, Fill.G, Fill.B, 0.90f);
    const FLinearColor Hover(FMath::Min(1.f, Fill.R + 0.12f), FMath::Min(1.f, Fill.G + 0.12f), FMath::Min(1.f, Fill.B + 0.12f), 0.96f);
    const FLinearColor Pressed(Fill.R * 0.82f, Fill.G * 0.82f, Fill.B * 0.82f, 1.f);
    FButtonStyle Style;
    Style.Normal    = FSlateRoundedBoxBrush(Base, 6.f, Gold, 1.f);
    Style.Hovered   = FSlateRoundedBoxBrush(Hover, 6.f, FLinearColor(.85f, .67f, .37f, 1.f), 1.f);
    Style.Pressed   = FSlateRoundedBoxBrush(Pressed, 6.f, Gold, 1.f);
    Style.Disabled  = Style.Normal;
    Style.Disabled.TintColor = FLinearColor(.5f, .5f, .5f, .65f);
    Style.NormalForeground = Style.HoveredForeground = Style.PressedForeground = theme::FG();
    Style.NormalPadding = Style.PressedPadding = FMargin(12.f, 9.f);
    Button->SetStyle(Style);
    Button->SetBackgroundColor(FLinearColor::White);
}

// Transparent (ghost) variant of the icon button — text/icon only, hover fill.
void ArtGhostIconButton(UButton* Button)
{
    if (!Button) return;
    FButtonStyle Style;
    Style.Normal    = FSlateRoundedBoxBrush(FLinearColor::Transparent, 6.f);
    Style.Hovered   = FSlateRoundedBoxBrush(FLinearColor(.13f, .17f, .18f, .6f), 6.f);
    Style.Pressed   = FSlateRoundedBoxBrush(FLinearColor(.3f, .065f, .04f, .96f), 6.f);
    Style.Disabled  = Style.Normal;
    Style.Disabled.TintColor = FLinearColor(.5f, .5f, .5f, .65f);
    Style.NormalForeground = Style.HoveredForeground = Style.PressedForeground = theme::FG();
    Style.NormalPadding = Style.PressedPadding = FMargin(12.f, 9.f);
    Button->SetStyle(Style);
    Button->SetBackgroundColor(FLinearColor::White);
}

}  // namespace

UBorn2FlapUIRenderer::UBorn2FlapUIRenderer()
    : RendererImpl(MakeUnique<Renderer>(*this))
    , AudioEngine(MakeUnique<born2flap::audio::FAudioEngine>())
{
}

// ---- action relay (UMG dynamic delegates → semantic component actions) ----

void UBorn2FlapActionRelay::OnKey(FInputChord Chord)
{
    if(Renderer.IsValid() && Composite && Chord.Key.IsValid())
    {
        // Modifier checkboxes of the capture dialog become composite text
        // ("LeftControl+LeftAlt+R") so the game can persist combinations.
        FString Text = Chord.Key.GetFName().ToString();
        if (Chord.bCtrl)  Text = TEXT("LeftControl+") + Text;
        if (Chord.bAlt)   Text = TEXT("LeftAlt+")     + Text;
        if (Chord.bShift) Text = TEXT("LeftShift+")   + Text;
        if (Chord.bCmd)   Text = TEXT("LeftCommand+") + Text;
        Renderer->EmitAction(Composite->Action,0,Text);
    }
}

void UBorn2FlapActionRelay::OnSlider(float Value)
{
    if (Renderer.IsValid())
        Renderer->HandleSliderChanged(Composite, Value);
}

void UBorn2FlapActionRelay::OnClick()
{
    if (Renderer.IsValid())
        Renderer->HandleClicked(Composite, OptionIndex);
}

void UBorn2FlapActionRelay::OnNumber(const FText& Text, ETextCommit::Type CommitMethod)
{
    if (Renderer.IsValid())
        Renderer->HandleNumberCommitted(Composite, Text, CommitMethod);
}

// ---- semantic action handling (value semantics, zero styling) -------------

void UBorn2FlapUIRenderer::EmitAction(const FString& Action, double Value, const FString& Text)
{
    if (Action.IsEmpty())
        return;
    // Re-entrancy guard: applying props to a freshly-built control must not
    // re-fire its semantic action. USlider::SetValue broadcasts OnValueChanged,
    // so a slider whose action handler rebuilds the tree (wind overrides) would
    // otherwise recurse Build -> SetValue -> action -> Build until stack over.
    if (bApplyingProps)
        return;
    OnComponentAction.Broadcast(Action, (float)Value, Text);
}

void UBorn2FlapUIRenderer::HandleSliderChanged(UBorn2FlapComposite* C, float Value)
{
    if (!C)
        return;

    // The native slider runs in *display* units (stored × scaling). Convert
    // back to the canonical stored unit before snapping/clamping/emitting, so
    // the backend always receives the value it authored (e.g. kg, not grams).
    double Scaling = FCString::Atof(*C->State.FindRef(TEXT("scaling")));
    if (Scaling <= 0.0) Scaling = 1.0;
    double Stored = (double)Value / Scaling;

    // Snap to step so a slider with step=1 lands on whole numbers (the readout
    // and the emitted value agree). Step/min/max are re-read from State.
    double Step = FCString::Atof(*C->State.FindRef(TEXT("step")));
    if (Step > 0.0)
        Stored = FMath::RoundToDouble(Stored / Step) * Step;

    const double Min = FCString::Atof(*C->State.FindRef(TEXT("min")));
    const double Max = FCString::Atof(*C->State.FindRef(TEXT("max")));
    if (C->State.Contains(TEXT("min")) && C->State.Contains(TEXT("max")))
        Stored = FMath::Clamp(Stored, Min, Max);

    const int32 D = FCString::Atoi(*C->State.FindRef(TEXT("decimals")));
    const FString Unit = C->State.FindRef(TEXT("unit"));
    C->State.Add(TEXT("value"), Readout(Stored * Scaling, D, Unit));
    if (UTextBlock* V = Cast<UTextBlock>(C->Part(TEXT("value"))))
        V->SetText(FText::FromString(C->State.FindRef(TEXT("value"))));

    EmitAction(C->Action, (float)Stored, TEXT(""));
}

void UBorn2FlapUIRenderer::HandleClicked(UBorn2FlapComposite* C, int32 OptionIndex)
{
    if (!C)
        return;

    const FString Type = C->SemanticType;

    // Section folding is intrinsic behaviour — it works with or without an
    // action key (the fold state itself is the semantics).
    if (Type == TEXT("Section"))
    {
        const bool bOpen = !C->State.FindRef(TEXT("open")).Equals(TEXT("1"));
        C->State.Add(TEXT("open"), bOpen ? TEXT("1") : TEXT("0"));
        ApplySectionFold(C, bOpen);
        EmitAction(C->Action, bOpen ? 1.0 : 0.0, TEXT(""));
        return;
    }

    if (C->Action.IsEmpty())
        return;

    if (Type == TEXT("Toggle"))
    {
        const bool bNow = !C->State.FindRef(TEXT("value")).Equals(TEXT("1"));
        C->State.Add(TEXT("value"), bNow ? TEXT("1") : TEXT("0"));
        ApplyToggleState(C);
        EmitAction(C->Action, bNow ? 1.0 : 0.0, TEXT(""));
    }
    else if (Type == TEXT("Select") && OptionIndex != INDEX_NONE)
    {
        C->State.Add(TEXT("selected"), FString::FromInt(OptionIndex));
        ApplySelectSelection(C, OptionIndex);
        EmitAction(C->Action, (double)OptionIndex, TEXT(""));
    }
    else if (Type == TEXT("Dropdown"))
    {
        if (OptionIndex == INDEX_NONE)
        {
            // Head clicked: toggle the options list open/closed.
            const bool bOpen = !C->State.FindRef(TEXT("open")).Equals(TEXT("1"));
            C->State.Add(TEXT("open"), bOpen ? TEXT("1") : TEXT("0"));
            if (UVerticalBox* List = Cast<UVerticalBox>(C->Part(TEXT("list"))))
                List->SetVisibility(bOpen ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        }
        else
        {
            C->State.Add(TEXT("selected"), FString::FromInt(OptionIndex));
            ApplyDropdownSelection(C, OptionIndex);
            EmitAction(C->Action, (double)OptionIndex, TEXT(""));
        }
    }
    else if (Type == TEXT("Segment") && OptionIndex != INDEX_NONE)
    {
        C->State.Add(TEXT("selected"), FString::FromInt(OptionIndex));
        ApplySegmentSelection(C, OptionIndex);
        EmitAction(C->Action, (double)OptionIndex, TEXT(""));
    }
    else
    {
        // Buttons may carry a `value` prop as their semantic payload (0 for a
        // "free flight" row, 1+ for a list index); plain buttons stay 1.
        const double V = C->State.Contains(TEXT("value"))
            ? FCString::Atof(*C->State.FindRef(TEXT("value"))) : 1.0;
        EmitAction(C->Action, V, TEXT(""));
    }
}

void UBorn2FlapUIRenderer::HandleNumberCommitted(UBorn2FlapComposite* C, const FText& Text, ETextCommit::Type Commit)
{
    if (!C || C->Action.IsEmpty())
        return;
    if (Commit != ETextCommit::OnEnter && Commit != ETextCommit::OnUserMovedFocus)
        return;

    double Value = FCString::Atof(*Text.ToString());
    const double Min = FCString::Atof(*C->State.FindRef(TEXT("min")));
    const double Max = FCString::Atof(*C->State.FindRef(TEXT("max")));
    if (C->State.Contains(TEXT("min")) && C->State.Contains(TEXT("max")))
        Value = FMath::Clamp(Value, Min, Max);

    const int32 D = FCString::Atoi(*C->State.FindRef(TEXT("decimals")));
    const FString Unit = C->State.FindRef(TEXT("unit"));
    C->State.Add(TEXT("value"), Readout(Value, D, Unit));
    if (UEditableTextBox* E = Cast<UEditableTextBox>(C->Part(TEXT("edit"))))
        E->SetText(FText::FromString(C->State.FindRef(TEXT("value"))));

    EmitAction(C->Action, Value, TEXT(""));
}

void UBorn2FlapUIRenderer::ApplyOpsJson(const FString& Json)
{
    const std::string Bytes = TCHAR_TO_UTF8(*Json);
    std::vector<FOp> Ops;
    if (!ParseOps(Bytes, Ops))
    {
        UE_LOG(LogTemp, Warning, TEXT("Born2FlapUIRenderer: failed to parse op JSON"));
        return;
    }
    ApplyParsedOps(MoveTemp(Ops));
}

void UBorn2FlapUIRenderer::ApplyOps(TArray<FOp>&& Ops)
{
    std::vector<FOp> Vec;
    Vec.reserve(Ops.Num());
    for (FOp& Op : Ops)
        Vec.push_back(MoveTemp(Op));
    ApplyParsedOps(MoveTemp(Vec));
}

void UBorn2FlapUIRenderer::ApplyParsedOps(std::vector<FOp>&& Ops)
{
    std::vector<FOp> TreeOps;
    TreeOps.reserve(Ops.size());
    for (FOp& Op : Ops)
    {
        if (Op.op == EOp::SetAudioParams)
        {
            if (AudioEngine)
                AudioEngine->SetParams(Op.voice, Op.props);
        }
        else
        {
            TreeOps.push_back(MoveTemp(Op));
        }
    }
    if (RendererImpl && !TreeOps.empty())
        RendererImpl->Apply(TreeOps);
}

void UBorn2FlapUIRenderer::SyncAutoWrap()
{
    if (!RendererImpl)
        return;
    // AutoWrapText alone lays out ONE line (UMG needs WrapTextAt > 0 to wrap).
    // Re-sync the wrap width to the slot width the last layout pass allotted,
    // so wrapped text reports its true multi-line height and the owning VBox /
    // ScrollBox grows vertically to fit. Converges within a frame or two.
    for (const auto& Pair : RendererImpl->widgets)
    {
        UTextBlock* T = Cast<UTextBlock>(Pair.second);
        if (!T || !T->GetAutoWrapText())
            continue;
        const float Width = T->GetCachedGeometry().GetLocalSize().X;
        if (Width <= 0.f)
            continue;  // not yet laid out (or collapsed) — re-check next pass
        if (!FMath::IsNearlyEqual(T->GetWrapTextAt(), Width))
            T->SetWrapTextAt(Width);
    }
}

void UBorn2FlapUIRenderer::SyncScrollbars()
{
    if (!RendererImpl)
        return;
    // Progressive-blur scrollbars: keep the thumb track inside the sharp safe
    // zone (inset by the top/bottom dissolve half-bands) so it never dissolves
    // into the frosted edge band. The half-bands are stored normalized (fraction
    // of the view height) at prop-apply time; here the cached geometry supplies
    // the real pixel height.
    for (const auto& Pair : RendererImpl->widgets)
    {
        UBorn2FlapComposite* C = Cast<UBorn2FlapComposite>(Pair.second);
        if (!C || C->SemanticType != TEXT("ScrollBlur"))
            continue;
        if (C->State.Contains(TEXT("sb_manual")))
            continue;  // explicit scrollbar_padding wins over the auto inset
        if (!C->State.Contains(TEXT("sb_edge")))
            continue;  // blur disabled — full-height track is correct
        UScrollBox* Scroll = Cast<UScrollBox>(C->Part(TEXT("scroll")));
        if (!Scroll)
            continue;
        const float H = Scroll->GetCachedGeometry().GetLocalSize().Y;
        if (H <= 0.f)
            continue;  // not laid out yet — retry next pass
        const float EdgeTop = FMath::Clamp(FCString::Atof(*C->State.FindRef(TEXT("sb_edge"))), 0.f, 0.5f);
        const float EdgeBot = FMath::Clamp(FCString::Atof(*C->State.FindRef(TEXT("sb_edge_bottom"))), 0.f, 0.5f);
        Scroll->SetScrollbarPadding(FMargin(0.f, EdgeTop * H, 0.f, EdgeBot * H));
    }
}

// ---- FRenderer host contract ----------------------------------------------

UWidget* UBorn2FlapUIRenderer::CreateInstance(const std::string& Type)
{
    const FString T(UTF8_TO_TCHAR(Type.c_str()));

    if(T==TEXT("KeySelector")) {
        auto* C=NewComposite(this,T);
        auto* Key=NewObject<UInputKeySelector>(this);
        auto* StyledButton=NewObject<UButton>(this); ArtButton(StyledButton);
        Key->SetButtonStyle(StyledButton->GetStyle());
        FTextBlockStyle TextStyle; TextStyle.SetFont(theme::Font(TEXT("m"),15)); TextStyle.SetColorAndOpacity(theme::FG());
        Key->SetTextStyle(TextStyle);
        Key->SetAllowModifierKeys(true); Key->SetAllowGamepadKeys(true);
        C->SetContent(Key); C->Parts.Add(TEXT("key"),Key);
        auto* Relay=NewObject<UBorn2FlapActionRelay>(this);
        Relay->Renderer=this; Relay->Composite=C; Relays.Add(Relay);
        Key->OnKeySelected.AddDynamic(Relay,&UBorn2FlapActionRelay::OnKey);
        return C;
    }
    // semantic composite components (pre-styled)
    if (T == TEXT("Panel") || T == TEXT("Value") || T == TEXT("Stat") ||
        T == TEXT("Gauge") || T == TEXT("Banner") || T == TEXT("Button") ||
        T == TEXT("IconButton") ||
        T == TEXT("Slider") || T == TEXT("Toggle") || T == TEXT("Select") ||
        T == TEXT("Segment") || T == TEXT("Dropdown") || T == TEXT("NumberBox") || T == TEXT("Field") ||
        T == TEXT("Caption") || T == TEXT("Section") ||
        T == TEXT("Divider") || T == TEXT("ScrollBlur") || T == TEXT("ScrollBox") || T == TEXT("Throttle"))
    {
        return BuildComponent(T);
    }

    // raw layout/leaf primitives
    if (Type == "Overlay")       return NewObject<UOverlay>(this);
    if (Type == "VerticalBox")   return NewObject<UVerticalBox>(this);
    if (Type == "HorizontalBox") return NewObject<UHorizontalBox>(this);
    if (Type == "Border")        return NewObject<UBorder>(this);
    if (Type == "TextBlock")     return NewObject<UTextBlock>(this);
    if (Type == "ProgressBar")   return NewObject<UProgressBar>(this);
    if (Type == "Image")         return NewObject<UImage>(this);
    if (Type == "Spacer")        return NewObject<USpacer>(this);
    if (Type == "ScaleBox") { auto* Scale=NewObject<UScaleBox>(this); Scale->SetStretch(EStretch::ScaleToFit); Scale->SetStretchDirection(EStretchDirection::DownOnly); return Scale; }
    if (Type == "SizeBox")       return NewObject<USizeBox>(this);
    if (Type == "WindArrow")     return NewObject<UBorn2FlapWindArrow>(this);
    if (Type == "Stick")         return NewObject<UBorn2FlapStick>(this);
    if (Type == "Sparkline")     return NewObject<UBorn2FlapSparkline>(this);

    UE_LOG(LogTemp, Warning, TEXT("Born2FlapUIRenderer: unknown widget type '%s'"), *T);
    return NewObject<UBorder>(this);
}

void UBorn2FlapUIRenderer::RemoveInstance(UWidget* W)
{
    if (!W)
        return;
    W->RemoveFromParent();
    W->MarkAsGarbage();
}

void UBorn2FlapUIRenderer::SetRoot(UWidget* W)
{
    RootWidget = W;
    AttachRoot();
}

void UBorn2FlapUIRenderer::AttachRoot()
{
    EnsureViewport();
    if (!ViewportCanvas || !RootWidget)
        return;
    if (RootWidget->Slot)
        return;  // already mounted in the canvas
    UCanvasPanelSlot* Slot = ViewportCanvas->AddChildToCanvas(RootWidget);
    Slot->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
    Slot->SetOffsets(FMargin(0.f));
}

void UBorn2FlapUIRenderer::EnsureAttached()
{
    AttachRoot();
}

void UBorn2FlapUIRenderer::AppendChild(UWidget* Parent, int32 Index, UWidget* Child)
{
    if (UBorn2FlapComposite* C = Cast<UBorn2FlapComposite>(Parent))
    {
        if (UPanelWidget* Panel = C->ContentPanel())
        {
            Panel->InsertChildAt(Index, Child);
            ApplyStoredLayout(Panel);
            // ScrollBlur's internal top/bottom padding: the declared children
            // (the rows VBox) are appended after props, so apply the cached pad
            // to the scroll slot here so the first/last rows can scroll clear of
            // the dissolve band.
            if (C->SemanticType == TEXT("ScrollBlur"))
            {
                // `pad` is the empty scroll space at both ends of the content so
                // the first/last rows can scroll clear of the dissolve band.
                // Defaults to a small inset for tiny lists; the menu's large
                // panels pass an explicit larger value.
                const FString PadStr = C->State.FindRef(TEXT("pad"));
                const float Pad = PadStr.IsEmpty() ? 24.f : FCString::Atof(*PadStr);
                if (UScrollBoxSlot* Slot = Cast<UScrollBoxSlot>(Child->Slot))
                    Slot->SetPadding(FMargin(0,C->State.Contains(TEXT("pad_top"))?FCString::Atof(*C->State.FindRef(TEXT("pad_top"))):Pad,
                        0,C->State.Contains(TEXT("pad_bottom"))?FCString::Atof(*C->State.FindRef(TEXT("pad_bottom"))):Pad));
            }
            ApplyChildMargin(Child);
        }
        return;
    }
    // Single-child content widgets (SizeBox / Border) host their child via
    // SetContent rather than an indexed child list.
    if (UScaleBox* Scale=Cast<UScaleBox>(Parent)) { Scale->SetContent(Child); return; }
    if (USizeBox* SB = Cast<USizeBox>(Parent)) { SB->SetContent(Child); return; }
    if (UBorder* B = Cast<UBorder>(Parent))    { B->SetContent(Child); return; }

    UPanelWidget* Panel = Cast<UPanelWidget>(Parent);
    if (!Panel)
        return;
    Panel->InsertChildAt(Index, Child);
    ApplyStoredLayout(Panel);
    ApplyChildMargin(Child);
}

void UBorn2FlapUIRenderer::RemoveChild(UWidget* Parent, int32 Index)
{
    UPanelWidget* Panel = Cast<UPanelWidget>(Parent);
    if (UBorn2FlapComposite* C = Cast<UBorn2FlapComposite>(Parent))
        Panel = C->ContentPanel();
    if (!Panel)
        return;
    if (Panel->GetChildAt(Index))
    {
        UWidget* Child = Panel->GetChildAt(Index);
        Panel->RemoveChildAt(Index);
        Child->MarkAsGarbage();
    }
}

void UBorn2FlapUIRenderer::UpdateProps(UWidget* W, const FProps& Props)
{
    if (UBorn2FlapComposite* C = Cast<UBorn2FlapComposite>(W))
        ApplyCompositeProps(C, Props);
    else
        ApplyPrimitiveProps(W, Props);
}

void UBorn2FlapUIRenderer::SetMaterialParams(UWidget* W, const FProps& Params)
{
    UMaterialInstanceDynamic* MID = GetOrCreateDynamicMaterial(W);
    if (!MID)
        return;
    for (const auto& KV : Params)
        MID->SetScalarParameterValue(FName(UTF8_TO_TCHAR(KV.first.c_str())), (float)KV.second.AsNumber());
}

void UBorn2FlapUIRenderer::SetViewportZOrder(int32 NewZOrder)
{
    if (ViewportZOrder == NewZOrder)
        return;
    ViewportZOrder = NewZOrder;
    if (RootHost)
    {
        // RemoveFromParent detaches the root from the game viewport without
        // destroying it; AddToViewport re-registers it at the new z-order.
        RootHost->RemoveFromParent();
        RootHost->AddToViewport(NewZOrder);
        UE_LOG(LogTemp, Display, TEXT("Born2FlapUIRenderer: viewport re-layered at ZOrder %d"), NewZOrder);
    }
}

void UBorn2FlapUIRenderer::Close()
{
    if (RootHost)
        RootHost->RemoveFromParent();
    RootHost = nullptr;
    ViewportCanvas = nullptr;
    RootWidget = nullptr;
}

void UBorn2FlapUIRenderer::BeginDestroy()
{
    MaterialCache.Empty();
    LayoutState.Empty();
    Relays.Empty();
    RendererImpl.Reset();
    Close();
    Super::BeginDestroy();
}

// ---- helpers ---------------------------------------------------------------

void UBorn2FlapUIRenderer::EnsureViewport()
{
    if (RootHost)
        return;
    UWorld* World = GetWorld();
    if (!World)
    {
        UE_LOG(LogTemp, Warning, TEXT("Born2FlapUIRenderer::EnsureViewport: no world"));
        return;
    }
    // CreateWidget bakes the owning player in at creation time. The splash
    // spawns from GameMode::BeginPlay, before the PlayerController exists, so
    // creating the host too early leaves it without an owning player and it
    // never attaches to a real viewport. Defer until a local player is live;
    // EnsureAttached() re-drives this once per splash tick.
    if (!World->GetFirstLocalPlayerFromController())
        return;
    RootHost = CreateWidget<UBorn2FlapRootWidget>(World);
    ViewportCanvas = NewObject<UCanvasPanel>(RootHost);
    RootHost->WidgetTree->RootWidget = ViewportCanvas;
    RootHost->AddToViewport(ViewportZOrder);
    UE_LOG(LogTemp, Display, TEXT("Born2FlapUIRenderer: viewport attached at ZOrder %d"), ViewportZOrder);
}

UMaterialInstanceDynamic* UBorn2FlapUIRenderer::GetOrCreateDynamicMaterial(UWidget* W)
{
    if (UMaterialInstanceDynamic* Cached = MaterialCache.FindRef(W))
        return Cached;

    UMaterialInstanceDynamic* MID = nullptr;
    if (UImage* Image = Cast<UImage>(W))
        MID = Image->GetDynamicMaterial();
    else if (UBorder* Border = Cast<UBorder>(W))
        MID = Border->GetDynamicMaterial();

    if (MID)
        MaterialCache.Add(W, MID);
    return MID;
}

// ---- semantic component factory -------------------------------------------

UBorn2FlapComposite* UBorn2FlapUIRenderer::BuildComponent(const FString& Type)
{
    if (Type == TEXT("Panel"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Panel"));
        C->SetPadding(FMargin(0));
        UOverlay* Glass = NewObject<UOverlay>(this);
        C->SetContent(Glass);
        UBackgroundBlur* Frost = NewObject<UBackgroundBlur>(this);
        Frost->SetBlurStrength(8.f);
        Frost->SetApplyAlphaToBlur(false);
        Frost->SetLowQualityFallbackBrush(FSlateRoundedBoxBrush(FLinearColor(.025f,.045f,.055f,.92f),8.f));
        auto* FrostSlot=Glass->AddChildToOverlay(Frost);FrostSlot->SetHorizontalAlignment(HAlign_Fill);FrostSlot->SetVerticalAlignment(VAlign_Fill);
        UImage* Hammer = NewObject<UImage>(this);
        static TStrongObjectPtr<UMaterialInterface> GlassMaterial(LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/UI/M_HammeredGlass.M_HammeredGlass")));
        if(GlassMaterial.IsValid()) Hammer->SetBrushFromMaterial(GlassMaterial.Get());
        Hammer->SetVisibility(ESlateVisibility::HitTestInvisible);
        auto* HammerSlot=Glass->AddChildToOverlay(Hammer);HammerSlot->SetHorizontalAlignment(HAlign_Fill);HammerSlot->SetVerticalAlignment(VAlign_Fill);
        UBorder* Frame = NewObject<UBorder>(this);
        Frame->SetBrush(FSlateRoundedBoxBrush(FLinearColor(.015f,.035f,.045f,.52f),8.f,FLinearColor(.56f,.46f,.28f,.65f),1.f));
        Frame->SetPadding(FMargin(20));
        auto* FrameSlot=Glass->AddChildToOverlay(Frame);FrameSlot->SetHorizontalAlignment(HAlign_Fill);FrameSlot->SetVerticalAlignment(VAlign_Fill);
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        Frame->SetContent(Body);
        UTextBlock* Title = NewObject<UTextBlock>(this);
        Title->SetFont(theme::Font(TEXT("s"), 12, true));
        Title->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Title->SetVisibility(ESlateVisibility::Collapsed);
        UBorder* Caption = NewObject<UBorder>(this);
        Caption->SetBrush(FSlateRoundedBoxBrush(FLinearColor(.04f,.065f,.075f,.88f),3.f,FLinearColor(.6f,.48f,.27f,.7f),1.f));
        Caption->SetPadding(FMargin(12,6));
        Caption->SetContent(Title);
        auto* CaptionSlot=Body->AddChildToVerticalBox(Caption);
        CaptionSlot->SetHorizontalAlignment(HAlign_Left);
        CaptionSlot->SetPadding(FMargin(0,0,0,12));
        Caption->SetVisibility(ESlateVisibility::Collapsed);
        UVerticalBox* Content = NewObject<UVerticalBox>(this);
        // The content region must fill the panel's body (which fills the
        // border) so a ScrollBox inside it gets a bounded height and scrolls
        // instead of overflowing the card.
        if (UVerticalBoxSlot* ContentSlot = Body->AddChildToVerticalBox(Content))
        {
            ContentSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            ContentSlot->SetVerticalAlignment(VAlign_Fill);
        }
        C->Parts.Add(TEXT("title"), Title);
        C->Parts.Add(TEXT("caption"), Caption);
        C->Parts.Add(TEXT("frame"), Frame);
        C->Parts.Add(TEXT("frost"), Frost);
        C->Parts.Add(TEXT("hammer"), Hammer);
        C->Content = Content;
        return C;
    }
    if (Type == TEXT("Value"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Value"));
        C->SetPadding(FMargin(8.f, 4.f));
        UHorizontalBox* Row = NewObject<UHorizontalBox>(this);
        C->SetContent(Row);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Row->AddChildToHorizontalBox(Label)->SetPadding(FMargin(0,0,12,0));
        UTextBlock* Value = NewObject<UTextBlock>(this);
        Value->SetFont(theme::Font(TEXT("m"), 15));
        Row->AddChildToHorizontalBox(Value);
        C->Parts.Add(TEXT("label"), Label);
        C->Parts.Add(TEXT("value"), Value);
        return C;
    }
    if (Type == TEXT("Stat"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Stat"));
        C->SetPadding(FMargin(8.f, 6.f));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        // Readout row: sign (quiet, colour-coded) + digits (bright) + unit
        // (small, dim, baseline-hugging). The label stays a caption below.
        UHorizontalBox* Row = NewObject<UHorizontalBox>(this);
        Body->AddChildToVerticalBox(Row);
        UTextBlock* Sign = NewObject<UTextBlock>(this);
        Sign->SetFont(theme::Font(TEXT("m"), 15));
        Sign->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Row->AddChildToHorizontalBox(Sign)->SetPadding(FMargin(0.f, 0.f, 2.f, 0.f));
        UTextBlock* Value = NewObject<UTextBlock>(this);
        Value->SetFont(theme::Font(TEXT("l"), 20));
        Row->AddChildToHorizontalBox(Value);
        UTextBlock* Unit = NewObject<UTextBlock>(this);
        Unit->SetFont(theme::Font(TEXT("s"), 12));
        Unit->SetColorAndOpacity(FSlateColor(FLinearColor(theme::FG_DIM().R, theme::FG_DIM().G, theme::FG_DIM().B, 0.82f)));
        UHorizontalBoxSlot* UnitSlot = Row->AddChildToHorizontalBox(Unit);
        UnitSlot->SetPadding(FMargin(5.f, 0.f, 0.f, 3.f));
        UnitSlot->SetVerticalAlignment(VAlign_Bottom);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Body->AddChildToVerticalBox(Label);
        C->Parts.Add(TEXT("sign"), Sign);
        C->Parts.Add(TEXT("value"), Value);
        C->Parts.Add(TEXT("unit"), Unit);
        C->Parts.Add(TEXT("label"), Label);
        return C;
    }
    if (Type == TEXT("Gauge"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Gauge"));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        UHorizontalBox* Head = NewObject<UHorizontalBox>(this);
        Body->AddChildToVerticalBox(Head);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Head->AddChildToHorizontalBox(Label)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        UTextBlock* ValueText = NewObject<UTextBlock>(this);
        ValueText->SetFont(theme::Font(TEXT("s"), 12, true));
        Head->AddChildToHorizontalBox(ValueText);
        UProgressBar* Bar = NewObject<UProgressBar>(this);
        FProgressBarStyle GaugeStyle;
        GaugeStyle.BackgroundImage = ArtBrush(TEXT("SliderTrackDark"),FVector2D(146,10),FMargin(.05f));
        GaugeStyle.FillImage = ArtBrush(TEXT("SliderTrack"),FVector2D(154,10),FMargin(.05f));
        Bar->SetWidgetStyle(GaugeStyle);
        Bar->SetFillColorAndOpacity(FLinearColor::White);
        Body->AddChildToVerticalBox(Bar);
        C->Parts.Add(TEXT("label"), Label);
        C->Parts.Add(TEXT("value"), ValueText);
        C->Parts.Add(TEXT("bar"), Bar);
        return C;
    }
    if (Type == TEXT("Banner"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Banner"));
        UHorizontalBox* Row = NewObject<UHorizontalBox>(this);
        C->SetContent(Row);
        UTextBlock* Text = NewObject<UTextBlock>(this);
        Text->SetFont(theme::Font(TEXT("m"), 15));
        Text->SetAutoWrapText(true);
        Row->AddChildToHorizontalBox(Text);
        C->Parts.Add(TEXT("text"), Text);
        return C;
    }
    if (Type == TEXT("Caption"))
    {
        // A floating header pill (mirrors the Panel's title caption) — used by
        // scroll pages so the header overlays the scroll instead of pushing it
        // down, letting content dissolve underneath it.
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Caption"));
        C->SetHorizontalAlignment(HAlign_Left);
        C->SetPadding(FMargin(0.f));
        UBorder* Pill = NewObject<UBorder>(this);
        Pill->SetBrush(FSlateRoundedBoxBrush(FLinearColor(.04f,.065f,.075f,.88f),3.f,FLinearColor(.6f,.48f,.27f,.7f),1.f));
        Pill->SetPadding(FMargin(12,6));
        UTextBlock* Title = NewObject<UTextBlock>(this);
        Title->SetFont(theme::Font(TEXT("s"), 12, true));
        Title->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Pill->SetContent(Title);
        C->SetContent(Pill);
        C->Parts.Add(TEXT("title"), Title);
        C->Parts.Add(TEXT("pill"), Pill);
        return C;
    }
    if (Type == TEXT("Button"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Button"));
        C->SetPadding(FMargin(0.f));
        UButton* Btn = NewObject<UButton>(this);
        Btn->SetBackgroundColor(theme::ACCENT());
        C->SetContent(Btn);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("m"), 15, true));
        Label->SetColorAndOpacity(FSlateColor(FLinearColor(0.06f, 0.06f, 0.08f, 1.0f)));
        Btn->SetContent(Label);
        ArtButton(Btn);
        C->Parts.Add(TEXT("button"), Btn);
        C->Parts.Add(TEXT("label"), Label);
        BindButton(Btn, C);
        return C;
    }
    if (Type == TEXT("IconButton"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("IconButton"));
        C->SetPadding(FMargin(0.f));
        UButton* Btn = NewObject<UButton>(this);
        C->SetContent(Btn);
        UHorizontalBox* Row = NewObject<UHorizontalBox>(this);
        Btn->SetContent(Row);
        UImage* Icon = NewObject<UImage>(this);
        Icon->SetBrushSize(FVector2D(22, 22));
        Icon->SetColorAndOpacity(theme::FG());
        Row->AddChildToHorizontalBox(Icon)->SetPadding(FMargin(0, 0, 6, 0));
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("m"), 13, true));
        Label->SetColorAndOpacity(FSlateColor(theme::FG()));
        Row->AddChildToHorizontalBox(Label);
        ArtIconButton(Btn, theme::FG_DIM());
        C->Parts.Add(TEXT("button"), Btn);
        C->Parts.Add(TEXT("icon"), Icon);
        C->Parts.Add(TEXT("label"), Label);
        BindButton(Btn, C);
        return C;
    }
    if (Type == TEXT("Slider"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Slider"));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        UHorizontalBox* Head = NewObject<UHorizontalBox>(this);
        Body->AddChildToVerticalBox(Head);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Head->AddChildToHorizontalBox(Label)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        UTextBlock* ValueText = NewObject<UTextBlock>(this);
        ValueText->SetFont(theme::Font(TEXT("s"), 12, true));
        Head->AddChildToHorizontalBox(ValueText);
        UTextBlock* HintText = NewObject<UTextBlock>(this);
        HintText->SetFont(theme::Font(TEXT("s"), 12));
        HintText->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Head->AddChildToHorizontalBox(HintText)->SetPadding(FMargin(8.f, 0.f, 0.f, 0.f));
        USlider* Slider = NewObject<USlider>(this);
        FSliderStyle SliderStyle;
        SliderStyle.NormalBarImage = ArtBrush(TEXT("SliderTrackDark"),FVector2D(146,8),FMargin(.05f));
        SliderStyle.HoveredBarImage = SliderStyle.DisabledBarImage = SliderStyle.NormalBarImage;
        SliderStyle.NormalThumbImage = ArtBrush(TEXT("SliderThumb"),FVector2D(20,20));
        SliderStyle.HoveredThumbImage = ArtBrush(TEXT("SliderThumbGold"),FVector2D(20,20));
        SliderStyle.DisabledThumbImage = SliderStyle.NormalThumbImage;
        SliderStyle.BarThickness = 8;
        Slider->SetWidgetStyle(SliderStyle);
        Slider->SetSliderBarColor(FLinearColor::White);
        Slider->SetSliderHandleColor(FLinearColor::White);
#if PLATFORM_IOS || PLATFORM_ANDROID
        // Touch target: the visual bar is only ~20px tall — far too small for a
        // finger. Wrap the slider in a SizeBox that enforces Apple's 44px minimum
        // hit height; the slider fills the slot, so the whole band is grabbable
        // while the bar/thumb keep their design size. Desktop keeps the tight hit
        // area for mouse precision.
        {
            USizeBox* TouchTarget = NewObject<USizeBox>(this);
            TouchTarget->SetMinDesiredHeight(44.0f);
            TouchTarget->SetContent(Slider);
            Body->AddChildToVerticalBox(TouchTarget);
        }
#else
        Body->AddChildToVerticalBox(Slider);
#endif
        C->Parts.Add(TEXT("label"), Label);
        C->Parts.Add(TEXT("value"), ValueText);
        C->Parts.Add(TEXT("hint"), HintText);
        C->Parts.Add(TEXT("slider"), Slider);
        BindSlider(Slider, C);
        return C;
    }
    if (Type == TEXT("Throttle"))
    {
        // A bottom-zero, latched throttle lever: a bare VERTICAL slider with no
        // label/readout header. Unlike a self-centring virtual joystick, a
        // slider rests at its value (USlider keeps the thumb where the finger
        // left it), and Orient_Vertical maps min (0) to the BOTTOM and max (1)
        // to the top — exactly the throttle semantics the mobile flight model
        // expects. Wrapped in a SizeBox so the whole tall band is touchable.
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Throttle"));
        C->SetPadding(FMargin(0.f));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        USlider* Slider = NewObject<USlider>(this);
        Slider->SetOrientation(Orient_Vertical);
        FSliderStyle SliderStyle;
        SliderStyle.NormalBarImage = ArtBrush(TEXT("SliderTrackDark"), FVector2D(10, 220), FMargin(.05f));
        SliderStyle.HoveredBarImage = SliderStyle.DisabledBarImage = SliderStyle.NormalBarImage;
        SliderStyle.NormalThumbImage = ArtBrush(TEXT("SliderThumb"), FVector2D(34, 34));
        SliderStyle.HoveredThumbImage = ArtBrush(TEXT("SliderThumbGold"), FVector2D(34, 34));
        SliderStyle.DisabledThumbImage = SliderStyle.NormalThumbImage;
        SliderStyle.BarThickness = 10;
        Slider->SetWidgetStyle(SliderStyle);
        Slider->SetSliderBarColor(FLinearColor::White);
        Slider->SetSliderHandleColor(FLinearColor::White);
        Slider->SetMinValue(0.f);
        Slider->SetMaxValue(1.f);
        Slider->SetStepSize(0.01f);
        Slider->SetValue(0.f);
        Body->AddChildToVerticalBox(Slider);
        C->Parts.Add(TEXT("slider"), Slider);
        BindSlider(Slider, C);
        return C;
    }
    if (Type == TEXT("Toggle"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Toggle"));
        C->SetPadding(FMargin(0.f));
        UButton* Btn = NewObject<UButton>(this);
        // No surrounding box: the toggle is just the label with a small switch
        // sprite underneath (the sprite is a placeholder to be animated later).
        // The button stays a transparent hit target so only the sprite reads.
        FButtonStyle ToggleStyle;
        ToggleStyle.Normal    = FSlateRoundedBoxBrush(FLinearColor::Transparent, 3.f);
        ToggleStyle.Hovered   = FSlateRoundedBoxBrush(FLinearColor(.13f,.17f,.18f,.4f), 3.f);
        ToggleStyle.Pressed   = FSlateRoundedBoxBrush(FLinearColor(.13f,.17f,.18f,.5f), 3.f);
        ToggleStyle.Disabled  = ToggleStyle.Normal;
        ToggleStyle.NormalForeground = ToggleStyle.HoveredForeground = ToggleStyle.PressedForeground = theme::FG();
        ToggleStyle.NormalPadding = ToggleStyle.PressedPadding = FMargin(4.f, 4.f);
        Btn->SetStyle(ToggleStyle);
        Btn->SetBackgroundColor(FLinearColor::White);
        C->SetContent(Btn);

        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        Btn->SetContent(Body);

        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Body->AddChildToVerticalBox(Label)->SetPadding(FMargin(0,0,0,5));

        UHorizontalBox* Row = NewObject<UHorizontalBox>(this);
        Body->AddChildToVerticalBox(Row);

        UImage* Switch = NewObject<UImage>(this);
        Switch->SetBrush(ArtBrush(TEXT("ToggleOff"),FVector2D(40,22)));
        Row->AddChildToHorizontalBox(Switch)->SetPadding(FMargin(0,0,8,0));
        C->Parts.Add(TEXT("switch"),Switch);

        UTextBlock* Value = NewObject<UTextBlock>(this);
        Value->SetFont(theme::Font(TEXT("s"), 12, true));
        Row->AddChildToHorizontalBox(Value);
        C->Parts.Add(TEXT("label"), Label);
        C->Parts.Add(TEXT("value"), Value);
        C->Parts.Add(TEXT("button"), Btn);
        BindButton(Btn, C);
        return C;
    }
    if (Type == TEXT("Select"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Select"));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Label->SetVisibility(ESlateVisibility::Collapsed);
        Body->AddChildToVerticalBox(Label);
        UHorizontalBox* Options = NewObject<UHorizontalBox>(this);
        Body->AddChildToVerticalBox(Options);
        C->Parts.Add(TEXT("label"), Label);
        C->Parts.Add(TEXT("options"), Options);
        return C;
    }
    if (Type == TEXT("Dropdown"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Dropdown"));
        C->SetPadding(FMargin(0.f));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Body->AddChildToVerticalBox(Label);
        // Head button shows the current selection; clicking it toggles the list.
        UButton* Head = NewObject<UButton>(this);
        ArtButton(Head, false, false);
        UTextBlock* HeadLabel = NewObject<UTextBlock>(this);
        HeadLabel->SetFont(theme::Font(TEXT("m"), 14));
        HeadLabel->SetColorAndOpacity(FSlateColor(theme::FG()));
        Head->SetContent(HeadLabel);
        Body->AddChildToVerticalBox(Head);
        // Options list (collapsed until the head is clicked).
        UVerticalBox* List = NewObject<UVerticalBox>(this);
        List->SetVisibility(ESlateVisibility::Collapsed);
        Body->AddChildToVerticalBox(List);
        C->Parts.Add(TEXT("label"), Label);
        C->Parts.Add(TEXT("head"), Head);
        C->Parts.Add(TEXT("headlabel"), HeadLabel);
        C->Parts.Add(TEXT("list"), List);
        BindButton(Head, C);
        return C;
    }
    if (Type == TEXT("Segment"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Segment"));
        C->SetPadding(FMargin(2.f));
        // The shared track behind the cells — one rounded pill with a single
        // outline; the cells themselves carry no border (see ArtSegment).
        C->SetBrush(FSlateRoundedBoxBrush(
            FLinearColor(.015f,.04f,.05f,.2f), theme::Radius(8.f),
            FLinearColor(.56f,.46f,.28f,.16f), 1.f));
        UHorizontalBox* Track = NewObject<UHorizontalBox>(this);
        C->SetContent(Track);
        C->Parts.Add(TEXT("options"), Track);
        return C;
    }
    if (Type == TEXT("NumberBox"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("NumberBox"));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        UHorizontalBox* Head = NewObject<UHorizontalBox>(this);
        Body->AddChildToVerticalBox(Head);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Head->AddChildToHorizontalBox(Label)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        UEditableTextBox* Edit = NewObject<UEditableTextBox>(this);
        FEditableTextBoxStyle Style = Edit->WidgetStyle;
        Style.TextStyle.Font = theme::Font(TEXT("m"), 14);
        Style.TextStyle.ColorAndOpacity = FSlateColor(theme::FG());
        Style.BackgroundImageNormal = ArtBrush(TEXT("Field"),FVector2D(188,77),FMargin(.1f,.22f));
        Style.BackgroundImageHovered = Style.BackgroundImageFocused = Style.BackgroundImageReadOnly = Style.BackgroundImageNormal;
        Edit->SetWidgetStyle(Style);
        Head->AddChildToHorizontalBox(Edit);
        C->Parts.Add(TEXT("label"), Label);
        C->Parts.Add(TEXT("edit"), Edit);
        BindNumber(Edit, C);
        return C;
    }
    if (Type == TEXT("Field"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Field"));
        C->SetPadding(FMargin(0.f));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        UTextBlock* Label = NewObject<UTextBlock>(this);
        Label->SetFont(theme::Font(TEXT("s"), 12));
        Label->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        Body->AddChildToVerticalBox(Label);
        UVerticalBox* Control = NewObject<UVerticalBox>(this);
        Body->AddChildToVerticalBox(Control);
        C->Parts.Add(TEXT("label"), Label);
        C->Content = Control;
        return C;
    }
    if (Type == TEXT("Section"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Section"));
        UVerticalBox* Body = NewObject<UVerticalBox>(this);
        C->SetContent(Body);
        UButton* Header = NewObject<UButton>(this);
        Header->SetBackgroundColor(theme::BG_SOLID());
        ArtButton(Header,false,true);
        Body->AddChildToVerticalBox(Header);
        UHorizontalBox* HeadRow = NewObject<UHorizontalBox>(this);
        Header->SetContent(HeadRow);
        UTextBlock* Arrow = NewObject<UTextBlock>(this);
        Arrow->SetFont(theme::Font(TEXT("m"), 14));
        Arrow->SetColorAndOpacity(FSlateColor(theme::ACCENT()));
        Arrow->SetText(FText::FromString(TEXT("▾")));
        HeadRow->AddChildToHorizontalBox(Arrow);
        UTextBlock* Title = NewObject<UTextBlock>(this);
        Title->SetFont(theme::Font(TEXT("m"), 14, true));
        HeadRow->AddChildToHorizontalBox(Title);
        UVerticalBox* Content = NewObject<UVerticalBox>(this);
        Body->AddChildToVerticalBox(Content);
        C->Parts.Add(TEXT("header"), Header);
        C->Parts.Add(TEXT("arrow"), Arrow);
        C->Parts.Add(TEXT("title"), Title);
        C->Content = Content;
        BindButton(Header, C);
        return C;
    }
    if (Type == TEXT("Divider"))
    {
        UBorn2FlapComposite* C = NewComposite(this, TEXT("Divider"));
        C->SetPadding(FMargin(0.f));
        C->SetBrush(FSlateRoundedBoxBrush(
            FLinearColor(theme::FG_DIM().R, theme::FG_DIM().G, theme::FG_DIM().B, 0.25f),
            theme::Radius(0.5f)));
        USpacer* Sp = NewObject<USpacer>(this);
        Sp->SetSize(FVector2D(1.f, 1.f));
        C->SetContent(Sp);
        C->Parts.Add(TEXT("spacer"), Sp);
        return C;
    }
    if (Type == TEXT("ScrollBlur") || Type == TEXT("ScrollBox"))
    {
        // A ScrollBox wrapped in a URetainerBox so the *content* is genuinely
        // post-processed: the retainer effect material (M_ScrollRetainerBlur)
        // samples the rendered content and progressively blurs + dissolves it
        // toward the top/bottom edges (safe zone stays sharp, then frosted
        // glass refraction, then void). Unlike the old overlay veil this blurs
        // the actual scroll content, not just a frosted tint on top of it.
        UBorn2FlapComposite* C = NewComposite(this, TEXT("ScrollBlur"));
        C->SetPadding(FMargin(0.f));

        UScrollBox* Scroll = NewObject<UScrollBox>(this);
        // Touch devices need a visible scrollbar or the clipped list reads as
        // if it ends at the first row. The retainer material keeps the bar
        // sharp inside the safe zone; only the edge band dissolves.
        Scroll->SetScrollBarVisibility(ESlateVisibility::Visible);

        URetainerBox* Retainer = NewObject<URetainerBox>(this);
        static TStrongObjectPtr<UMaterialInterface> ScrollRetainerMat(
            LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/UI/M_ScrollRetainerBlur.M_ScrollRetainerBlur")));
        if (ScrollRetainerMat.IsValid())
        {
            UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(ScrollRetainerMat.Get(), this);
            // Blur is opt-in: the effect material is bound in ApplyCompositeProps
            // only when the semantic `scroll_blur` prop is set, so a plain
            // ScrollBox stays a passthrough scroll region by default.
            // Cache the dynamic instance so per-prop scalar updates reach it
            // (the retainer only exposes GetEffectMaterial once built).
            MaterialCache.Add(Retainer, MID);
        }
        // "Texture" matches the material's TextureSampleParameter2D name; the
        // retainer binds its render target to it every frame.
        Retainer->SetTextureParameter(TEXT("Texture"));
        Retainer->SetContent(Scroll);
        C->SetContent(Retainer);

        C->Parts.Add(TEXT("scroll"), Scroll);
        C->Parts.Add(TEXT("retainer"), Retainer);
        C->Content = Scroll;   // declared children scroll inside the ScrollBox
        return C;
    }

    return NewComposite(this, TEXT("Panel"));
}

// ---- semantic prop application --------------------------------------------

void UBorn2FlapUIRenderer::ApplyCompositeProps(UBorn2FlapComposite* C, const FProps& Props)
{
    // While a control's props are applied programmatically, its setters may
    // broadcast value-changed delegates (USlider::SetValue does). Suppress the
    // resulting semantic actions so a rebuild cannot re-enter Build().
    TGuardValue<bool> Guard(bApplyingProps, true);

    const FString Type = C->SemanticType;
    const FString Tone = ToneOf(Props);
    const FLinearColor ToneColor = theme::Tone(Tone, theme::FG());
    const bool bInteractive = (Type == TEXT("Button") || Type == TEXT("Slider") ||
                               Type == TEXT("Throttle") ||
                               Type == TEXT("Toggle") || Type == TEXT("Select") ||
                               Type == TEXT("Segment") || Type == TEXT("Dropdown") ||
                               Type == TEXT("NumberBox") ||
                               Type == TEXT("Section"));

    // common
    if (Props.count("visible"))
    {
        const bool v = VisibleValue(Props.at("visible"));
        C->SetVisibility(v ? (bInteractive ? ESlateVisibility::Visible : ESlateVisibility::SelfHitTestInvisible)
                           : ESlateVisibility::Collapsed);
    }
    if (Props.count("opacity"))
        C->SetRenderOpacity(Num(Props.at("opacity"), 1.0));
    if (Props.count("padding"))
        C->SetPadding(ParseMargin(Props.at("padding")));
    if (Props.count("margin"))
    {
        C->Margin = ParseMargin(Props.at("margin"));
        C->bHasMargin = true;
    }
    if (Props.count("action"))
        C->Action = Str(Props.at("action"));
    if(Props.count("tooltip")) C->SetToolTipText(FText::FromString(Str(Props.at("tooltip"))));
    else if(bInteractive && Props.count("label")) C->SetToolTipText(FText::FromString(Str(Props.at("label"))));

    if (Type == TEXT("Panel"))
    {
        UTextBlock* Title = Cast<UTextBlock>(C->Part(TEXT("title")));
        if (Props.count("title") && Title) SetText(Title, Props.at("title"));
        if(Props.count("title"))
            if(auto* Caption=C->Part(TEXT("caption"))) Caption->SetVisibility(Str(Props.at("title")).IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
        C->SetPadding(FMargin(0));
        if(auto* Frame=Cast<UBorder>(C->Part(TEXT("frame"))))
        {
            Frame->SetPadding(Props.count("padding") ? ParseMargin(Props.at("padding")) : FMargin(16));
            if(Props.count("bg") && Str(Props.at("bg"))==TEXT("solid"))
                Frame->SetBrush(FSlateRoundedBoxBrush(FLinearColor(.015f,.03f,.04f,.78f),8.f,FLinearColor(.56f,.46f,.28f,.7f),1.f));
        }
        if (!Tone.IsEmpty() && Title) Title->SetColorAndOpacity(FSlateColor(ToneColor));
        if (Props.count("bg"))
        {
            const FString Bg = Str(Props.at("bg"));
            if (Bg == TEXT("clear") || Bg == TEXT("none"))
                C->SetBrush(FSlateRoundedBoxBrush(FLinearColor(0.f, 0.f, 0.f, 0.f), theme::Radius()));
            const bool Clear=Bg == TEXT("clear") || Bg == TEXT("none");
            for(const TCHAR* Part : {TEXT("frost"),TEXT("hammer")})
                if(auto* W=C->Part(Part)) W->SetVisibility(Clear ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
        }
        else if (!Tone.IsEmpty())
        {
            C->SetBrush(FSlateRoundedBoxBrush(FLinearColor::Transparent,6.f));
        }
        if (C->ContentPanel())
            StoreContainerLayout(C->ContentPanel(), Props);
    }
    else if(Type==TEXT("KeySelector")) {
        if(Props.count("key")) if(auto* K=Cast<UInputKeySelector>(C->Part(TEXT("key"))))
        {
            FInputChord Chord(FKey(FName(*Str(Props.at("key")))));
            // `mods` carries the action's modifier bitmask so the selector's
            // checkboxes come up pre-ticked for existing combinations.
            if (Props.count("mods"))
            {
                const uint8 M = (uint8)Props.at("mods").AsNumber(0);
                Chord.bCtrl  = (M & born2flap::keybinds::ModCtrl)  != 0;
                Chord.bAlt   = (M & born2flap::keybinds::ModAlt)   != 0;
                Chord.bShift = (M & born2flap::keybinds::ModShift) != 0;
                Chord.bCmd   = (M & born2flap::keybinds::ModCmd)   != 0;
            }
            K->SetSelectedKey(Chord);
        }
    }
    else if (Type == TEXT("ScrollBlur"))
    {
        // Progressive content blur via the retainer effect material. Blur is ON
        // by default (`scroll_blur: false` explicitly disables it): the composite
        // is always built as SemanticType "ScrollBlur", whether the source node
        // was `ScrollBlur` or `ScrollBox`. `edge` is the TOP dissolve half-band
        // (0..0.5); "auto" (or absent) derives it from the title-safe inset.
        // `edge_bottom` (alias `edgeBottom`) is the BOTTOM half-band. `blur` /
        // `amount` / `refract` / `refractScale` / `void` tune the material.
        URetainerBox* Retainer = Cast<URetainerBox>(C->Part(TEXT("retainer")));
        const bool bBlur = !(Props.count("scroll_blur") && !Props.at("scroll_blur").AsBool(true));
        if (Retainer)
        {
            UMaterialInstanceDynamic* MID = bBlur ? GetOrCreateDynamicMaterial(Retainer) : nullptr;
            Retainer->SetEffectMaterial(MID);

            float Edge = AutoSafeAreaEdge();
            if (Props.count("edge"))
            {
                const FValue& E = Props.at("edge");
                if (E.kind != FValue::Kind::String)
                    Edge = FMath::Clamp((float)E.AsNumber(Edge), 0.0f, 0.5f);
                // "auto" keeps the safe-area-derived default.
            }
            float EdgeBottom = AutoSafeAreaBottomEdge();
            const char* EdgeBottomKey = Props.count("edge_bottom") ? "edge_bottom" : "edgeBottom";
            if (Props.count(EdgeBottomKey))
            {
                const FValue& E = Props.at(EdgeBottomKey);
                if (E.kind != FValue::Kind::String)
                    EdgeBottom = FMath::Clamp((float)E.AsNumber(EdgeBottom), 0.0f, 0.5f);
            }

            if (MID)
            {
                auto PropFloat = [&](const char* Key, float Dflt) -> float
                {
                    auto it = Props.find(Key);
                    return it == Props.end() ? Dflt : (float)it->second.AsNumber(Dflt);
                };

                FProps Params;
                auto SParam = [&Params](const char* Name, float Value)
                {
                    FValue V; V.kind = FValue::Kind::Number; V.num = Value;
                    Params[Name] = V;
                };
                SParam("EdgeSize",     Edge);
                SParam("EdgeBottom",   EdgeBottom);
                SParam("Amount",       PropFloat("amount", 0.85f));
                SParam("BlurRadius",   PropFloat("blur", 0.02f));
                SParam("Refract",      PropFloat("refract", 0.35f));
                SParam("RefractScale", PropFloat("refractScale", 6.0f));
                SParam("Void",         PropFloat("void", 0.9f));
                SetMaterialParams(Retainer, Params);
            }

            // Remember the sharp-zone half-bands (normalized to the view height)
            // so the post-layout pass can keep the scrollbar track inside the
            // safe area instead of dissolving into the blur band.
            if (bBlur)
            {
                C->State.Add(TEXT("sb_edge"), FString::SanitizeFloat(Edge));
                C->State.Add(TEXT("sb_edge_bottom"), FString::SanitizeFloat(EdgeBottom));
            }
            else
            {
                C->State.Remove(TEXT("sb_edge"));
                C->State.Remove(TEXT("sb_edge_bottom"));
            }
        }
        if (Props.count("pad"))
            C->State.Add(TEXT("pad"), FString::SanitizeFloat((float)Props.at("pad").AsNumber(0.0)));
        for(const char* Key : {"pad_top","pad_bottom"}) if(Props.count(Key))
            C->State.Add(UTF8_TO_TCHAR(Key), FString::SanitizeFloat(Num(Props.at(Key),0)));
        if(auto* Scroll=Cast<UScrollBox>(C->Part(TEXT("scroll"))))
        {
            for(int32 I=0;I<Scroll->GetChildrenCount();++I)
                if(auto* Slot=Cast<UScrollBoxSlot>(Scroll->GetChildAt(I)->Slot)) {
                    const float Pad=FCString::Atof(*C->State.FindRef(TEXT("pad")));
                    Slot->SetPadding(FMargin(0,C->State.Contains(TEXT("pad_top"))?FCString::Atof(*C->State.FindRef(TEXT("pad_top"))):Pad,
                        0,C->State.Contains(TEXT("pad_bottom"))?FCString::Atof(*C->State.FindRef(TEXT("pad_bottom"))):Pad));
                }
            // `scrollbar_padding` insets the scrollbar track from the view's
            // edges — it sizes AND repositions the scrollbar (right inset pulls
            // it off the content edge; top/bottom insets shorten the thumb
            // track). Authored via UMGSS (`ScrollBox { scrollbar_padding: .. }`)
            // or inline in UMGHAML. A single number = uniform inset; also
            // accepts [left,top,right,bottom] / [horizontal,vertical] like
            // `padding`/`margin`.
            const char* ScrollbarKey = Props.count("scrollbar_padding") ? "scrollbar_padding" : "scrollbarPadding";
            if (Props.count(ScrollbarKey))
            {
                Scroll->SetScrollbarPadding(ParseMargin(Props.at(ScrollbarKey)));
                C->State.Add(TEXT("sb_manual"), TEXT("1"));
            }
            else
            {
                C->State.Remove(TEXT("sb_manual"));
            }
        }
    }
    else if (Type == TEXT("Value") || Type == TEXT("Stat"))
    {
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        UTextBlock* Value = Cast<UTextBlock>(C->Part(TEXT("value")));
        UTextBlock* Sign = Cast<UTextBlock>(C->Part(TEXT("sign")));
        UTextBlock* Unit = Cast<UTextBlock>(C->Part(TEXT("unit")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));

        const bool bV = Props.count("value") != 0;
        const bool bU = Props.count("unit") != 0;
        if (bV) C->State.Add(TEXT("value"), FormatValue(Props.at("value"), Props));
        if (bU) C->State.Add(TEXT("unit"), Str(Props.at("unit")));
        if (bV || bU)
        {
            const FString D = C->State.FindRef(TEXT("value"));
            if (Sign && Value)
            {
                // Stat: the leading sign gets its own quiet glyph — the minus
                // in a soft warm tone, the plus in plain dim — so the digits
                // stay steady and the sign never widens the readout column.
                FString SignText;
                FString NumText = D;
                if (D.Len() > 0 && (D[0] == TEXT('+') || D[0] == TEXT('-')))
                {
                    SignText = D.Left(1);
                    NumText = D.Mid(1);
                }
                Sign->SetText(FText::FromString(SignText));
                Sign->SetVisibility(SignText.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
                Sign->SetColorAndOpacity(FSlateColor(SignText == TEXT("-")
                    ? FLinearColor(theme::WARN().R, theme::WARN().G, theme::WARN().B, 0.92f)
                    : theme::FG_DIM()));
                Value->SetText(FText::FromString(NumText));
            }
            else if (Value)
            {
                Value->SetText(FText::FromString(D));
            }
            if (Unit)
            {
                const FString U = C->State.FindRef(TEXT("unit"));
                Unit->SetText(FText::FromString(U));
                Unit->SetVisibility(U.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
            }
        }
        if (!Tone.IsEmpty() && Value) Value->SetColorAndOpacity(FSlateColor(ToneColor));
        StyleText(Value, Props);
    }
    else if (Type == TEXT("Gauge"))
    {
        UProgressBar* Bar = Cast<UProgressBar>(C->Part(TEXT("bar")));
        UTextBlock* ValueTxt = Cast<UTextBlock>(C->Part(TEXT("value")));
        UTextBlock* LabelTxt = Cast<UTextBlock>(C->Part(TEXT("label")));
        if (Props.count("label") && LabelTxt) SetText(LabelTxt, Props.at("label"));
        if (!Tone.IsEmpty() && Bar) Bar->SetFillColorAndOpacity(ToneColor);
        if (!Tone.IsEmpty() && ValueTxt) ValueTxt->SetColorAndOpacity(FSlateColor(ToneColor));

        const bool bV = Props.count("value") != 0;
        const bool bU = Props.count("unit") != 0;
        const bool bR = Props.count("readout") != 0;
        const bool bLo = Props.count("min") != 0;
        const bool bHi = Props.count("max") != 0;
        if (bV) C->State.Add(TEXT("value"), FormatValue(Props.at("value"), Props));
        if (bU) C->State.Add(TEXT("unit"), Str(Props.at("unit")));
        // `readout` overrides the composed text (the battery shows volts per
        // cell + total while the numeric value still drives the bar).
        if (bR) C->State.Add(TEXT("readout"), Str(Props.at("readout")));
        if (bV || bU || bR)
        {
            FString D = C->State.FindRef(TEXT("readout"));
            if (D.IsEmpty())
            {
                D = C->State.FindRef(TEXT("value"));
                D += C->State.FindRef(TEXT("unit"));
            }
            if (ValueTxt) ValueTxt->SetText(FText::FromString(D));
        }
        if (bV || bLo || bHi)
        {
            const float Min = bLo ? Num(Props.at("min"), 0.0) : 0.0f;
            const float Max = bHi ? Num(Props.at("max"), 1.0) : 1.0f;
            const float Vv  = bV  ? Num(Props.at("value"), 0.0) : 0.0f;
            const float Pct = (Max > Min) ? FMath::Clamp((Vv - Min) / (Max - Min), 0.f, 1.f)
                                          : FMath::Clamp(Vv, 0.f, 1.f);
            if (Bar) Bar->SetPercent(Pct);
        }
        StyleText(ValueTxt, Props);
    }
    else if (Type == TEXT("Banner"))
    {
        UTextBlock* Text = Cast<UTextBlock>(C->Part(TEXT("text")));
        if (Props.count("text") && Text) SetText(Text, Props.at("text"));
        if (!Tone.IsEmpty())
        {
            C->SetBrush(FSlateRoundedBoxBrush(FLinearColor::Transparent,3.f));
            if (Text)
            {
                // `alpha` (0..1) fades the whole banner in/out — the HUD drives
                // it every tick for the pop-in/fade-out reward toasts.
                FLinearColor BannerColor = ToneColor;
                if (Props.count("alpha"))
                    BannerColor.A *= FMath::Clamp((float)Num(Props.at("alpha"), 1.0), 0.f, 1.f);
                Text->SetColorAndOpacity(FSlateColor(BannerColor));
            }
        }
        StyleText(Text, Props);
    }
    else if (Type == TEXT("Caption"))
    {
        UTextBlock* Title = Cast<UTextBlock>(C->Part(TEXT("title")));
        if(Props.count("title") && Title) SetText(Title,Props.at("title"));
        else if (Props.count("text") && Title) SetText(Title, Props.at("text"));
        else if (Props.count("label") && Title) SetText(Title, Props.at("label"));
        if (!Tone.IsEmpty() && Title) Title->SetColorAndOpacity(FSlateColor(ToneColor));
    }
    else if (Type == TEXT("Button"))
    {
        UButton* Btn = Cast<UButton>(C->Part(TEXT("button")));
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));
        if (Props.count("disabled") && Btn) Btn->SetIsEnabled(!Props.at("disabled").AsBool(false));
        // Optional semantic payload: the click emits this number instead of 1
        // (list rows keyed by index — e.g. the SCENARIOS tab's per-scenario
        // buttons emit 0 = free flight, 1+ = the scenario's list index).
        if (Props.count("value"))
            C->State.Add(TEXT("value"), FString::SanitizeFloat(Num(Props.at("value"), 0.0)));

        const bool bGhost = (Tone == TEXT("ghost") || Tone == TEXT("ghost-active"));
        if (bGhost)
        {
            ArtGhostButton(Btn, Tone == TEXT("ghost-active"));
        }
        else
        {
            if (!Tone.IsEmpty() && Btn) Btn->SetBackgroundColor(ToneColor);
            if (!Tone.IsEmpty() && Label)
                Label->SetColorAndOpacity(FSlateColor(FLinearColor(0.06f, 0.06f, 0.08f, 1.0f)));
            ArtButton(Btn, Tone == TEXT("good") || Tone == TEXT("danger"));
        }
        StyleText(Label, Props);
    }
    else if (Type == TEXT("IconButton"))
    {
        UButton* Btn = Cast<UButton>(C->Part(TEXT("button")));
        UImage* Icon = Cast<UImage>(C->Part(TEXT("icon")));
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        if (Props.count("icon") && Icon)
        {
            if (UTexture2D* Tex = ResolveIcon(Str(Props.at("icon"))))
            {
                Icon->SetBrushFromTexture(Tex);
                Icon->SetBrushSize(FVector2D(22, 22));
            }
        }
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));
        // A label-less IconButton is a pure icon (the text collapses, no dead gap).
        if (Label)
            Label->SetVisibility(Label->GetText().IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
        if (Props.count("disabled") && Btn) Btn->SetIsEnabled(!Props.at("disabled").AsBool(false));

        const bool bGhost = (Tone == TEXT("ghost") || Tone == TEXT("ghost-active"));
        if (bGhost) ArtGhostIconButton(Btn);
        else ArtIconButton(Btn, Tone.IsEmpty() ? theme::FG_DIM() : ToneColor);
        const FLinearColor Ink = bGhost ? theme::FG() : FLinearColor(0.06f, 0.06f, 0.08f, 1.0f);
        if (Icon) Icon->SetColorAndOpacity(Ink);
        if (Label) Label->SetColorAndOpacity(FSlateColor(Ink));
        StyleText(Label, Props);
    }
    else if (Type == TEXT("Slider") || Type == TEXT("Throttle"))
    {
        USlider* Slider = Cast<USlider>(C->Part(TEXT("slider")));
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        UTextBlock* ValueTxt = Cast<UTextBlock>(C->Part(TEXT("value")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));

        // Author the *stored* unit from props, but on a partial `update_props`
        // (the reconciler only sends changed keys — e.g. just `value` after a
        // slider drag) the min/max/step/scaling keys are absent. Fall back to
        // the semantic cache rather than re-deriving them from the native
        // slider (which already runs in scaled *display* units) and rather than
        // resetting `scaling` to 1.0. Losing the scaling factor here made the
        // relay emit grams as though they were kg, so the backend clamped body
        // mass straight back to the 2 kg maximum.
        auto Authored = [&](const char* Key, double Fallback) -> double {
            if (Props.count(Key)) return Props.at(Key).AsNumber();
            const FString FKey(Key);
            if (C->State.Contains(FKey)) return FCString::Atof(*C->State.FindRef(FKey));
            return Fallback;
        };
        double Scaling = Authored("scaling", 1.0);
        if (Scaling <= 0.0) Scaling = 1.0;
        double Min  = Authored("min",  Slider ? (double)Slider->GetMinValue() : 0.0);
        double Max  = Authored("max",  Slider ? (double)Slider->GetMaxValue() : 1.0);
        double Step = Authored("step", Slider ? (double)Slider->GetStepSize() : 0.01);

        if (Slider)
        {
            Slider->SetMinValue((float)(Min * Scaling));
            Slider->SetMaxValue((float)(Max * Scaling));
            Slider->SetStepSize((float)(Step * Scaling));
        }

        // Semantic cache: the relay snaps/clamps/formats from these on move.
        C->State.Add(TEXT("min"), FString::SanitizeFloat((float)Min));
        C->State.Add(TEXT("max"), FString::SanitizeFloat((float)Max));
        C->State.Add(TEXT("step"), FString::SanitizeFloat((float)Step));
        C->State.Add(TEXT("scaling"), FString::SanitizeFloat((float)Scaling));
        C->State.Add(TEXT("decimals"), FString::FromInt(DecimalsFor(Props, Step * Scaling)));
        if (Props.count("unit")) C->State.Add(TEXT("unit"), Str(Props.at("unit")));

        double Value = Props.count("value") ? Props.at("value").AsNumber()
                                            : (Slider ? (double)Slider->GetValue() / Scaling : 0.0);
        if (Props.count("value") && Slider) Slider->SetValue((float)(Value * Scaling));
        const int32 D = FCString::Atoi(*C->State.FindRef(TEXT("decimals")));
        const FString Unit = C->State.FindRef(TEXT("unit"));
        C->State.Add(TEXT("value"), Readout(Value * Scaling, D, Unit));
        if (ValueTxt) ValueTxt->SetText(FText::FromString(C->State.FindRef(TEXT("value"))));
        if (UTextBlock* HintTxt = Cast<UTextBlock>(C->Part(TEXT("hint"))))
        {
            if (Props.count("hint")) SetText(HintTxt, Props.at("hint"));
            else { HintTxt->SetText(FText::GetEmpty()); HintTxt->SetVisibility(ESlateVisibility::Collapsed); }
        }

        if (!Tone.IsEmpty() && Slider) Slider->SetSliderHandleColor(ToneColor);
        if (!Tone.IsEmpty() && ValueTxt) ValueTxt->SetColorAndOpacity(FSlateColor(ToneColor));
        if (Props.count("disabled") && Slider) Slider->SetIsEnabled(!Props.at("disabled").AsBool(false));
        StyleText(ValueTxt, Props);
    }
    else if (Type == TEXT("Toggle"))
    {
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));
        if (Props.count("on"))   C->State.Add(TEXT("on"),   Str(Props.at("on")));
        if (Props.count("off"))  C->State.Add(TEXT("off"),  Str(Props.at("off")));
        if (Props.count("value"))
        {
            C->State.Add(TEXT("value"), Props.at("value").AsBool(false) ? TEXT("1") : TEXT("0"));
            ApplyToggleState(C);
        }
    }
    else if (Type == TEXT("Select"))
    {
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));
        if (Props.count("options"))
            RebuildSelectOptions(C, Props.at("options"));
        if (Props.count("value"))
        {
            const int32 Index = (int32)Props.at("value").AsNumber(0);
            C->State.Add(TEXT("selected"), FString::FromInt(Index));
            ApplySelectSelection(C, Index);
        }
    }
    else if (Type == TEXT("Dropdown"))
    {
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));
        if (Props.count("options"))
            RebuildDropdownOptions(C, Props.at("options"));
        if (Props.count("value"))
        {
            const int32 Index = (int32)Props.at("value").AsNumber(-1);
            C->State.Add(TEXT("selected"), FString::FromInt(Index));
            ApplyDropdownSelection(C, Index);
        }
    }
    else if (Type == TEXT("Segment"))
    {
        if (Props.count("options"))
            RebuildSegmentOptions(C, Props.at("options"));
        if (Props.count("value"))
        {
            const int32 Index = (int32)Props.at("value").AsNumber(0);
            C->State.Add(TEXT("selected"), FString::FromInt(Index));
            ApplySegmentSelection(C, Index);
        }
        if (Props.count("disabled"))
        {
            UHorizontalBox* Track = Cast<UHorizontalBox>(C->Part(TEXT("options")));
            if (Track)
                for (int32 i = 0; i < Track->GetChildrenCount(); ++i)
                    if (UButton* B = Cast<UButton>(Track->GetChildAt(i)))
                        B->SetIsEnabled(!Props.at("disabled").AsBool(false));
        }
    }
    else if (Type == TEXT("NumberBox"))
    {
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        UEditableTextBox* Edit = Cast<UEditableTextBox>(C->Part(TEXT("edit")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));

        double Min = 0.0, Max = 0.0, Step = 0.0;
        if (Props.count("min"))  Min  = Props.at("min").AsNumber();
        if (Props.count("max"))  Max  = Props.at("max").AsNumber();
        if (Props.count("step")) Step = Props.at("step").AsNumber();
        C->State.Add(TEXT("min"), FString::SanitizeFloat((float)Min));
        C->State.Add(TEXT("max"), FString::SanitizeFloat((float)Max));
        if (Props.count("unit")) C->State.Add(TEXT("unit"), Str(Props.at("unit")));
        C->State.Add(TEXT("decimals"), FString::FromInt(DecimalsFor(Props, Step)));

        double Value = Props.count("value") ? Props.at("value").AsNumber() : 0.0;
        const int32 D = FCString::Atoi(*C->State.FindRef(TEXT("decimals")));
        const FString Unit = C->State.FindRef(TEXT("unit"));
        C->State.Add(TEXT("value"), Readout(Value, D, Unit));
        if (Props.count("value") && Edit)
            Edit->SetText(FText::FromString(C->State.FindRef(TEXT("value"))));
        if (Props.count("placeholder") && Edit)
            Edit->SetHintText(FText::FromString(Str(Props.at("placeholder"))));
        if (Props.count("disabled") && Edit)
            Edit->SetIsReadOnly(Props.at("disabled").AsBool(false));
    }
    else if (Type == TEXT("Field"))
    {
        UTextBlock* Label = Cast<UTextBlock>(C->Part(TEXT("label")));
        if (Props.count("label") && Label) SetText(Label, Props.at("label"));
        if (C->ContentPanel())
            StoreContainerLayout(C->ContentPanel(), Props);
    }
    else if (Type == TEXT("Section"))
    {
        UTextBlock* Title = Cast<UTextBlock>(C->Part(TEXT("title")));
        if (Props.count("title") && Title) SetText(Title, Props.at("title"));
        if (Props.count("open"))
        {
            const bool bOpen = Props.at("open").AsBool(true);
            C->State.Add(TEXT("open"), bOpen ? TEXT("1") : TEXT("0"));
            ApplySectionFold(C, bOpen);
        }
        if (Props.count("disabled"))
            if (UButton* H = Cast<UButton>(C->Part(TEXT("header"))))
                H->SetIsEnabled(!Props.at("disabled").AsBool(false));
    }
    else if (Type == TEXT("Divider"))
    {
        if (Props.count("height"))
        {
            if (USpacer* Sp = Cast<USpacer>(C->Part(TEXT("spacer"))))
                Sp->SetSize(FVector2D(1.f, Num(Props.at("height"), 1.0)));
        }
        if (!Tone.IsEmpty())
            C->SetBrush(FSlateRoundedBoxBrush(theme::ToneAt(Tone, theme::FG_DIM(), 0.35f), theme::Radius(0.5f)));
    }
}

void UBorn2FlapUIRenderer::ApplyPrimitiveProps(UWidget* W, const FProps& Props)
{
    if (Props.count("visible"))
    {
        const bool v = VisibleValue(Props.at("visible"));
        W->SetVisibility(v ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (Props.count("opacity"))
        W->SetRenderOpacity(Num(Props.at("opacity"), 1.0));
    if(Props.count("tooltip")) W->SetToolTipText(FText::FromString(Str(Props.at("tooltip"))));

    if (UTextBlock* T = Cast<UTextBlock>(W))
    {
        if (Props.count("text") || Props.count("value"))
        {
            const FValue& V = Props.count("text") ? Props.at("text") : Props.at("value");
            SetText(T, V);
        }
        if (!ToneOf(Props).IsEmpty())
            T->SetColorAndOpacity(FSlateColor(theme::Tone(ToneOf(Props), theme::FG())));
        StyleText(T, Props);
    }
    else if (USlider* S = Cast<USlider>(W))
    {
        if (Props.count("value")) S->SetValue(Num(Props.at("value"), 0.0));
        if (Props.count("min")) S->SetMinValue(Num(Props.at("min"), 0.0));
        if (Props.count("max")) S->SetMaxValue(Num(Props.at("max"), 1.0));
        if (Props.count("step")) S->SetStepSize(Num(Props.at("step"), 0.01));
    }
    else if (UProgressBar* B = Cast<UProgressBar>(W))
    {
        if (Props.count("value")) B->SetPercent(Num(Props.at("value"), 0.0));
        if (!ToneOf(Props).IsEmpty())
            B->SetFillColorAndOpacity(theme::Tone(ToneOf(Props), theme::ACCENT()));
    }
    else if (UImage* Im = Cast<UImage>(W))
    {
        if (Props.count("texture"))
            if (UTexture2D* Tex = GetOrLoadTexture(Str(Props.at("texture"))))
                Im->SetBrushFromTexture(Tex);
        if (!ToneOf(Props).IsEmpty())
            Im->SetColorAndOpacity(theme::Tone(ToneOf(Props), theme::FG()));
    }
        else if (UBorder* Br = Cast<UBorder>(W))
        {
            // Raw Border primitives get an explicit brush only when `bg` asks for one
            // (used by modal dialogs for their full-bleed scrim). Default = transparent.
            if (Props.count("bg"))
            {
                const FString Bg = Str(Props.at("bg"));
                if (Bg == TEXT("scrim"))
                    Br->SetBrush(FSlateRoundedBoxBrush(FLinearColor(0.f, 0.f, 0.f, 0.55f), 0.f));
                else if (Bg == TEXT("solid"))
                    Br->SetBrush(FSlateRoundedBoxBrush(FLinearColor(.015f, .03f, .04f, .78f), 8.f, FLinearColor(.56f, .46f, .28f, .7f), 1.f));
            }
        }
    else if (UBorn2FlapWindArrow* A = Cast<UBorn2FlapWindArrow>(W))
    {
        if (Props.count("angle")) A->SetAngle(Num(Props.at("angle"), 0.0));
        if (Props.count("size") || Props.count("arrowsize"))
            A->SetArrowSize(SizeOrNum(Props.count("size") ? Props.at("size") : Props.at("arrowsize"), 28.0));
        if (!ToneOf(Props).IsEmpty())
            A->SetColor(theme::Tone(ToneOf(Props), theme::INFO()));
    }
    else if (UBorn2FlapStick* St = Cast<UBorn2FlapStick>(W))
    {
        if (Props.count("x")) St->SetX(Num(Props.at("x"), 0.0));
        if (Props.count("y")) St->SetY(Num(Props.at("y"), 0.0));
        if (Props.count("size")) St->SetStickSize(SizeOrNum(Props.at("size"), 160.0));
        if (!ToneOf(Props).IsEmpty())
            St->SetColor(theme::Tone(ToneOf(Props), theme::INFO()));
    }
    else if (UBorn2FlapSparkline* Spk = Cast<UBorn2FlapSparkline>(W))
    {
        if (Props.count("values"))
        {
            TArray<float> Vals;
            const FValue& V = Props.at("values");
            if (V.kind == FValue::Kind::Array)
                for (const FValue& E : V.arr) Vals.Add((float)E.AsNumber());
            Spk->SetValues(Vals);
        }
        if (Props.count("size")) Spk->SetSize(FVector2D(SizeOrNum(Props.at("size"), 320.0), 72.0));
        if (!ToneOf(Props).IsEmpty())
            Spk->SetColor(theme::Tone(ToneOf(Props), theme::INFO()));
    }
    else if (USizeBox* SB = Cast<USizeBox>(W))
    {
        if (Props.count("width"))  SB->SetWidthOverride(ClampedWindowSize(Num(Props.at("width"), 0.0), true));
        if (Props.count("height")) SB->SetHeightOverride(ClampedWindowSize(Num(Props.at("height"), 0.0), false));
    }
    else if (USpacer* Sp = Cast<USpacer>(W))
    {
        if (Props.count("size") || Props.count("width") || Props.count("height"))
        {
            float W2 = Props.count("width") ? Num(Props.at("width"), 0.0) : 0.0f;
            float H2 = Props.count("height") ? Num(Props.at("height"), 0.0) : 0.0f;
            if (Props.count("size")) { W2 = H2 = SizeOrNum(Props.at("size"), 0.0); }
            Sp->SetSize(FVector2D(W2, H2));
        }
    }

    if (UPanelWidget* P = Cast<UPanelWidget>(W))
        StoreContainerLayout(P, Props);
    // Text updates may uncollapse empty labels; explicit page visibility wins.
    if(Props.count("visible")) W->SetVisibility(VisibleValue(Props.at("visible")) ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}

// ---- interactivity wiring (thin, event-only — no styling) ------------------

void UBorn2FlapUIRenderer::BindSlider(USlider* S, UBorn2FlapComposite* C)
{
    if (!S || !C)
        return;
    UBorn2FlapActionRelay* R = NewObject<UBorn2FlapActionRelay>(this);
    R->Renderer = this;
    R->Composite = C;
    Relays.Add(R);
    S->OnValueChanged.AddDynamic(R, &UBorn2FlapActionRelay::OnSlider);
}

void UBorn2FlapUIRenderer::BindButton(UButton* B, UBorn2FlapComposite* C, int32 OptionIndex)
{
    if (!B || !C)
        return;
    UBorn2FlapActionRelay* R = NewObject<UBorn2FlapActionRelay>(this);
    R->Renderer = this;
    R->Composite = C;
    R->OptionIndex = OptionIndex;
    Relays.Add(R);
    B->OnClicked.AddDynamic(R, &UBorn2FlapActionRelay::OnClick);
}

void UBorn2FlapUIRenderer::BindNumber(UEditableTextBox* E, UBorn2FlapComposite* C)
{
    if (!E || !C)
        return;
    UBorn2FlapActionRelay* R = NewObject<UBorn2FlapActionRelay>(this);
    R->Renderer = this;
    R->Composite = C;
    Relays.Add(R);
    E->OnTextCommitted.AddDynamic(R, &UBorn2FlapActionRelay::OnNumber);
}

// Rebuild a Select's option buttons from a semantic `options` array of labels.
// The selected option carries the accent tone; others are muted. Each option
// is a self-describing button: it reports its own index via the shared relay.
void UBorn2FlapUIRenderer::RebuildSelectOptions(UBorn2FlapComposite* C, const FValue& Options)
{
    if (!C)
        return;
    UHorizontalBox* Box = Cast<UHorizontalBox>(C->Part(TEXT("options")));
    if (!Box)
        return;

    Box->ClearChildren();

    TArray<FString> Labels;
    if (Options.kind == FValue::Kind::Array)
        for (const FValue& O : Options.arr)
            Labels.Add(Str(O));
    else if (Options.kind == FValue::Kind::String)
        Labels.Add(Str(Options));

    FString Csv;
    const bool Weather=C->Action.StartsWith(TEXT("weather."));
    C->State.Add(TEXT("weather"),Weather ? TEXT("1") : TEXT("0"));
    for (int32 i = 0; i < Labels.Num(); ++i)
    {
        UButton* B = NewObject<UButton>(this);
        B->SetBackgroundColor(theme::BG_SOLID());
        UTextBlock* L = NewObject<UTextBlock>(this);
        L->SetFont(theme::Font(TEXT("s"), 12));
        L->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        L->SetText(FText::FromString(Labels[i]));
        B->SetContent(L);
        ArtButton(B,false,true);
        const TCHAR* Icon = nullptr;
        if(Labels[i] == TEXT("Sunny") || Labels[i] == TEXT("Parhelion")) Icon=TEXT("Sun");
        else if(Labels[i] == TEXT("Cloudy") || Labels[i] == TEXT("Mist")) Icon=TEXT("Cloud");
        else if(Labels[i] == TEXT("Gentle rain")) Icon=TEXT("Rain");
        else if(Labels[i] == TEXT("Moonlit night")) Icon=TEXT("Moon");
        if(Weather)
        {
            const FString Key=Labels[i].ToLower();
            if(!Icon) Icon=(Key==TEXT("sunny") || Key==TEXT("parhelion")) ? TEXT("Sun") : Key.Contains(TEXT("rain")) ? TEXT("Rain") : TEXT("Cloud");
            UVerticalBox* Cell=NewObject<UVerticalBox>(this);
            UImage* Badge=NewObject<UImage>(this);
            Badge->SetBrush(ArtBrush(Icon,FVector2D(70,70)));
            B->SetContent(Badge);WeatherButton(B,false);
            Cell->AddChildToVerticalBox(B)->SetHorizontalAlignment(HAlign_Center);
            L->SetColorAndOpacity(theme::FG());L->SetJustification(ETextJustify::Center);
            auto* LabelSlot=Cell->AddChildToVerticalBox(L);LabelSlot->SetPadding(FMargin(0,7,0,0));
            B->SetToolTipText(FText::FromString(Labels[i]+TEXT(" — select this weather for the current world. Wind and soundscape change with the weather.")));
            Box->AddChildToHorizontalBox(Cell)->SetPadding(FMargin(5,5));
        }
        else {Box->AddChildToHorizontalBox(B)->SetPadding(FMargin(3,4));B->SetToolTipText(FText::FromString(Labels[i]));}
        BindButton(B, C, i);
        Csv += (i ? TEXT(",") : TEXT("")) + Labels[i];
    }
    C->State.Add(TEXT("options"), Csv);
}

void UBorn2FlapUIRenderer::ApplySelectSelection(UBorn2FlapComposite* C, int32 Index)
{
    if (!C)
        return;
    UHorizontalBox* Box = Cast<UHorizontalBox>(C->Part(TEXT("options")));
    if (!Box)
        return;
    const int32 N = Box->GetChildrenCount();
    for (int32 i = 0; i < N; ++i)
    {
        UWidget* Child = Box->GetChildAt(i);
        UButton* B = Cast<UButton>(Child);
        if(auto* Cell=Cast<UVerticalBox>(Child)) B=Cast<UButton>(Cell->GetChildAt(0));
        UTextBlock* L = B ? Cast<UTextBlock>(B->GetContent()) : nullptr;
        if(B && C->State.FindRef(TEXT("weather"))==TEXT("1")) WeatherButton(B,i==Index);
        else ArtButton(B,i == Index,true);
        if (L) L->SetColorAndOpacity(FSlateColor::UseForeground());
    }
}

// Rebuild a Dropdown's option list. The head (a single button showing the
// current selection) toggles this list open/closed; each option is a button
// that reports its own index through the shared relay.
void UBorn2FlapUIRenderer::RebuildDropdownOptions(UBorn2FlapComposite* C, const FValue& Options)
{
    if (!C)
        return;
    UVerticalBox* List = Cast<UVerticalBox>(C->Part(TEXT("list")));
    if (!List)
        return;
    List->ClearChildren();

    TArray<FString> Labels;
    if (Options.kind == FValue::Kind::Array)
        for (const FValue& O : Options.arr)
            Labels.Add(Str(O));
    else if (Options.kind == FValue::Kind::String)
        Labels.Add(Str(Options));

    for (int32 i = 0; i < Labels.Num(); ++i)
    {
        UButton* B = NewObject<UButton>(this);
        B->SetBackgroundColor(theme::BG_SOLID());
        UTextBlock* L = NewObject<UTextBlock>(this);
        L->SetFont(theme::Font(TEXT("s"), 12));
        L->SetColorAndOpacity(FSlateColor(theme::FG_DIM()));
        L->SetText(FText::FromString(Labels[i]));
        B->SetContent(L);
        ArtButton(B, false, false);
        List->AddChildToVerticalBox(B);
        B->SetToolTipText(FText::FromString(Labels[i]));
        BindButton(B, C, i);
    }
}

void UBorn2FlapUIRenderer::ApplyDropdownSelection(UBorn2FlapComposite* C, int32 Index)
{
    if (!C)
        return;
    if (UTextBlock* Head = Cast<UTextBlock>(C->Part(TEXT("headlabel"))))
    {
        FString HeadText = TEXT("CUSTOM / manual");
        if (UVerticalBox* List = Cast<UVerticalBox>(C->Part(TEXT("list"))))
            if (Index >= 0 && Index < List->GetChildrenCount())
                if (UButton* B = Cast<UButton>(List->GetChildAt(Index)))
                    if (UTextBlock* L = Cast<UTextBlock>(B->GetContent()))
                        HeadText = L->GetText().ToString();
        Head->SetText(FText::FromString(HeadText));
    }
    if (UVerticalBox* List = Cast<UVerticalBox>(C->Part(TEXT("list"))))
        List->SetVisibility(ESlateVisibility::Collapsed);
    C->State.Add(TEXT("open"), TEXT("0"));
}

// Rebuild a Segment's cells from a semantic `options` array. Unlike Select
// (spaced tab buttons), the cells are connected: equal-width fills inside one
// rounded track, with only the first/last outer corners rounded.
void UBorn2FlapUIRenderer::RebuildSegmentOptions(UBorn2FlapComposite* C, const FValue& Options)
{
    if (!C)
        return;
    UHorizontalBox* Track = Cast<UHorizontalBox>(C->Part(TEXT("options")));
    if (!Track)
        return;

    Track->ClearChildren();

    TArray<FString> Labels;
    if (Options.kind == FValue::Kind::Array)
        for (const FValue& O : Options.arr)
            Labels.Add(Str(O));
    else if (Options.kind == FValue::Kind::String)
        Labels.Add(Str(Options));

    for (int32 i = 0; i < Labels.Num(); ++i)
    {
        UButton* B = NewObject<UButton>(this);
        B->SetBackgroundColor(FLinearColor::White);
        UTextBlock* L = NewObject<UTextBlock>(this);
        L->SetFont(theme::Font(TEXT("s"), 12));
        L->SetJustification(ETextJustify::Center);
        L->SetText(FText::FromString(Labels[i]));
        B->SetContent(L);
        UHorizontalBoxSlot* Slot = Track->AddChildToHorizontalBox(B);
        Slot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        Slot->SetHorizontalAlignment(HAlign_Fill);
        B->SetToolTipText(FText::FromString(Labels[i]));
        BindButton(B, C, i);
    }

    // Re-apply the stored selection so a fresh build reflects it immediately
    // (an explicit `value` in this update corrects it right after).
    ApplySegmentSelection(C, FCString::Atoi(*C->State.FindRef(TEXT("selected"))));
}

void UBorn2FlapUIRenderer::ApplySegmentSelection(UBorn2FlapComposite* C, int32 Index)
{
    if (!C)
        return;
    UHorizontalBox* Track = Cast<UHorizontalBox>(C->Part(TEXT("options")));
    if (!Track)
        return;
    const int32 N = Track->GetChildrenCount();
    for (int32 i = 0; i < N; ++i)
    {
        UButton* B = Cast<UButton>(Track->GetChildAt(i));
        ArtSegment(B, i == Index, i, N);
    }
}

void UBorn2FlapUIRenderer::ApplyToggleState(UBorn2FlapComposite* C)
{
    if (!C)
        return;
    const bool bOn = C->State.FindRef(TEXT("value")).Equals(TEXT("1"));
    // No box: the button stays a transparent hit target; only the switch sprite
    // and its tiny on/off caption change.
    if(auto* Switch=Cast<UImage>(C->Part(TEXT("switch"))))
        Switch->SetBrush(ArtBrush(bOn ? TEXT("ToggleOn") : TEXT("ToggleOff"),FVector2D(40,22)));
    if (UTextBlock* V = Cast<UTextBlock>(C->Part(TEXT("value"))))
    {
        const FString On  = C->State.FindRef(TEXT("on")).IsEmpty()  ? TEXT("ON")  : C->State.FindRef(TEXT("on"));
        const FString Off = C->State.FindRef(TEXT("off")).IsEmpty() ? TEXT("OFF") : C->State.FindRef(TEXT("off"));
        V->SetText(FText::FromString(bOn ? On : Off));
        V->SetColorAndOpacity(FSlateColor(bOn ? theme::ACCENT() : theme::FG_DIM()));
    }
}

void UBorn2FlapUIRenderer::ApplySectionFold(UBorn2FlapComposite* C, bool bOpen)
{
    if (!C)
        return;
    if (UPanelWidget* Body = C->ContentPanel())
        Body->SetVisibility(bOpen ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (UTextBlock* Arrow = Cast<UTextBlock>(C->Part(TEXT("arrow"))))
        Arrow->SetText(FText::FromString(bOpen ? TEXT("▾") : TEXT("▸")));
}

// ---- layout ----------------------------------------------------------------

void UBorn2FlapUIRenderer::StoreContainerLayout(UPanelWidget* Panel, const FProps& Props)
{
    if (!Panel)
        return;

    FLayoutState S;
    if (FLayoutState* Existing = LayoutState.Find(Panel))
        S = *Existing;

    if (Props.count("spacing") || Props.count("gap"))
    {
        const FValue& V = Props.count("spacing") ? Props.at("spacing") : Props.at("gap");
        S.Spacing = Num(V, 0.0);
        S.bSpacing = true;
    }
    if (Props.count("align"))  { S.H = ParseHAlign(Props.at("align"));  S.bH = true; }
    if (Props.count("valign")) { S.V = ParseVAlign(Props.at("valign")); S.bV = true; }
    if (Props.count("margin")) { S.Margin = ParseMargin(Props.at("margin")); S.bMargin = true; }

    LayoutState.Add(Panel, S);
    ApplyStoredLayout(Panel);
}

void UBorn2FlapUIRenderer::ApplyStoredLayout(UPanelWidget* Panel)
{
    if (!Panel)
        return;
    const int32 N = Panel->GetChildrenCount();
    for (int32 i = 0; i < N; ++i)
        ApplyStoredLayoutToChild(Panel, i);
}

void UBorn2FlapUIRenderer::ApplyStoredLayoutToChild(UPanelWidget* Panel, int32 Index)
{
    const FLayoutState* S = LayoutState.Find(Panel);
    UWidget* Child = Panel->GetChildAt(Index);
    if (!Child || !Child->Slot)
        return;
    const int32 N = Panel->GetChildrenCount();

    // A ScrollBox — or a ScrollBlur composite wrapping one — placed in a linear
    // box slot defaults to "Automatic" sizing, so it reports its full content
    // height and overflows its panel instead of scrolling. Pin it to the
    // remaining space so it clips and scrolls. The check is recursive so an
    // Overlay (ScrollPage) wrapping the ScrollBlur also gets pinned.
    const bool bScrollable = Cast<UScrollBox>(Child) != nullptr || ContainsScrollable(Child);
    if (bScrollable)
    {
        if (UVerticalBoxSlot* VSlot = Cast<UVerticalBoxSlot>(Child->Slot))
        {
            VSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            VSlot->SetVerticalAlignment(VAlign_Fill);
        }
        else if (UHorizontalBoxSlot* HSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
        {
            HSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            HSlot->SetHorizontalAlignment(HAlign_Fill);
        }
    }

    // Overlay children fill by default — a full-bleed stack (the splash/menu
    // artwork depends on this). Explicit align/valign on the container wins.
    if (UOverlaySlot* OSlot = Cast<UOverlaySlot>(Child->Slot))
    {
        OSlot->SetHorizontalAlignment(S && S->bH ? S->H : HAlign_Fill);
        OSlot->SetVerticalAlignment(S && S->bV ? S->V : VAlign_Fill);
        OSlot->SetPadding(S && S->bMargin ? S->Margin : FMargin(0.f));
        return;
    }

    if (!S)
        return;

    if (UVerticalBoxSlot* VSlot = Cast<UVerticalBoxSlot>(Child->Slot))
    {
        if (S->bH) VSlot->SetHorizontalAlignment(S->H);
        if (S->bV) VSlot->SetVerticalAlignment(S->V);
        if (S->bSpacing) VSlot->SetPadding(FMargin(0.f, 0.f, 0.f, (Index == N - 1) ? 0.f : S->Spacing));
    }
    else if (UHorizontalBoxSlot* HSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
    {
        if (S->bH) HSlot->SetHorizontalAlignment(S->H);
        if (S->bV) HSlot->SetVerticalAlignment(S->V);
        if (S->bSpacing) HSlot->SetPadding(FMargin(0.f, 0.f, (Index == N - 1) ? 0.f : S->Spacing, 0.f));
    }
}
// Rendered integration tests exercise the same relays as UMG input delegates.
bool UBorn2FlapUIRenderer::TestActivateAction(const FString& Action, float Value)
{
    for(int32 I=Relays.Num()-1;I>=0;--I) {
        auto* R=Relays[I].Get();
        if(!R || !R->Composite || R->Composite->Action!=Action) continue;
        bool Mounted=false,Visible=true;
        for(UWidget* W=R->Composite;W;W=W->GetParent()) {
            Visible &= W->GetVisibility()!=ESlateVisibility::Collapsed && W->GetVisibility()!=ESlateVisibility::Hidden;
            if(W==RootWidget) { Mounted=true; break; }
        }
        if(!Mounted || !Visible) continue;
        const FString Type=R->Composite->SemanticType;
        if(Type==TEXT("Select") || Type==TEXT("Segment")) {
            if(R->OptionIndex!=FMath::RoundToInt(Value)) continue;
        }
        if(Type==TEXT("Slider")) R->OnSlider(Value); else R->OnClick();
        return true;
    }
    return false;
}