#include "Input/Born2FlapKeybinds.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/FileManager.h"

namespace
{

FString PreferencesPath()
{
    return FPaths::ProjectSavedDir() / (FParse::Param(FCommandLine::Get(), TEXT("B2FDesktopInputTest"))
        ? TEXT("Automation/FlightPreferences.ini") : TEXT("Config/FlightPreferences.ini"));
}

// Factory defaults — the catalogue itself. Order = display order on the page.
const born2flap::keybinds::FAction DefaultCatalog[] = {
    // ---- FLIGHT ----
    { TEXT("Throttle"),     TEXT("THROTTLE"),          TEXT("FLIGHT"), EKeys::W, 0 },
    { TEXT("PitchUp"),      TEXT("PITCH UP"),          TEXT("FLIGHT"), EKeys::Up, 0 },
    { TEXT("PitchDown"),    TEXT("PITCH DOWN"),        TEXT("FLIGHT"), EKeys::S, 0 },
    { TEXT("PitchDownAlt"), TEXT("PITCH DOWN (ALT)"),  TEXT("FLIGHT"), EKeys::Down, 0 },
    { TEXT("RollLeft"),     TEXT("ROLL LEFT"),         TEXT("FLIGHT"), EKeys::Left, 0 },
    { TEXT("RollRight"),    TEXT("ROLL RIGHT"),        TEXT("FLIGHT"), EKeys::Right, 0 },
    { TEXT("YawLeft"),      TEXT("TURN LEFT"),         TEXT("FLIGHT"), EKeys::A, 0 },
    { TEXT("YawRight"),     TEXT("TURN RIGHT"),        TEXT("FLIGHT"), EKeys::D, 0 },
    { TEXT("StrafeLeft"),   TEXT("STRAFE LEFT"),       TEXT("FLIGHT"), EKeys::G, 0 },
    { TEXT("StrafeRight"),  TEXT("STRAFE RIGHT"),      TEXT("FLIGHT"), EKeys::E, 0 },
    { TEXT("Launch"),       TEXT("LAUNCH"),            TEXT("FLIGHT"), EKeys::SpaceBar, 0 },
    { TEXT("Pickup"),       TEXT("PICKUP / CARRY"),    TEXT("FLIGHT"), EKeys::F, 0 },
    { TEXT("Reset"),        TEXT("RESET"),             TEXT("FLIGHT"), EKeys::R, 0 },
    { TEXT("ThrottleMode"), TEXT("THROTTLE MODE"),     TEXT("FLIGHT"), EKeys::N, 0 },
    { TEXT("WalkModifier"), TEXT("WALK MODE (HOLD)"),  TEXT("FLIGHT"), EKeys::LeftAlt, 0 },
    { TEXT("SprintModifier"),TEXT("SPRINT (HOLD)"),     TEXT("FLIGHT"), EKeys::LeftShift, 0 },
    { TEXT("SetRespawn"),   TEXT("MARK RESPAWN POINT"),TEXT("FLIGHT"), EKeys::R, born2flap::keybinds::ModAlt },
    // ---- CAMERA ----
    { TEXT("GroundView"),   TEXT("FOCUS BIRD/PILOT"),  TEXT("CAMERA"), EKeys::F6, 0 },
    { TEXT("FpvView"),      TEXT("PERSPECTIVE 1ST/3RD"),TEXT("CAMERA"), EKeys::V, 0 },
    { TEXT("FpvAngleDown"), TEXT("FPV ANGLE DOWN"),    TEXT("CAMERA"), EKeys::Q, 0 },
    { TEXT("FpvAngleUp"),   TEXT("FPV ANGLE UP"),      TEXT("CAMERA"), EKeys::E, 0 },
    { TEXT("CameraRotLeft"),TEXT("CAMERA ROTATE LEFT"),TEXT("CAMERA"), EKeys::Z, 0 },
    { TEXT("CameraRotRight"),TEXT("CAMERA ROTATE RIGHT"),TEXT("CAMERA"), EKeys::X, 0 },
    { TEXT("CameraPitchUp"),TEXT("CAMERA TILT UP"),    TEXT("CAMERA"), EKeys::T, 0 },
    { TEXT("CameraPitchDown"),TEXT("CAMERA TILT DOWN"),TEXT("CAMERA"), EKeys::G, 0 },
    { TEXT("CameraRaise"),   TEXT("CAMERA RAISE"),      TEXT("CAMERA"), EKeys::PageUp, 0 },
    { TEXT("CameraLower"),   TEXT("CAMERA LOWER"),      TEXT("CAMERA"), EKeys::PageDown, 0 },
    { TEXT("ResetView"),    TEXT("RESET VIEW"),        TEXT("CAMERA"), EKeys::J, 0 },
    { TEXT("FollowToggle"), TEXT("AUTO-FOLLOW BIRD"),  TEXT("CAMERA"), EKeys::C, 0 },
    { TEXT("FreeCamera"),   TEXT("FREE CAMERA"),       TEXT("CAMERA"), EKeys::MiddleMouseButton, 0 },
    // ---- UI ----
    { TEXT("TogglePoi"),    TEXT("POI OVERLAY"),       TEXT("UI"),     EKeys::F8, 0 },
    { TEXT("ToggleMenu"),   TEXT("MAIN MENU"),         TEXT("UI"),     EKeys::F10, 0 },
    { TEXT("ToggleRc"),     TEXT("RC SETTINGS"),       TEXT("UI"),     EKeys::F3, 0 },
    { TEXT("ToggleUi"),     TEXT("HIDE ALL UI"),       TEXT("UI"),     EKeys::F7, 0 },
    { TEXT("ClosePanel"),   TEXT("CLOSE / BACK"),      TEXT("UI"),     EKeys::Escape, 0 },
    // ---- DEBUG / HUD ----
    { TEXT("ToggleChannels"),TEXT("CHANNELS"),         TEXT("DEBUG"),  EKeys::F2, 0 },
    { TEXT("ToggleVectors"), TEXT("VECTORS"),          TEXT("DEBUG"),  EKeys::F5, 0 },
    { TEXT("ToggleMouseInd"),TEXT("INPUT OVERLAY"),    TEXT("DEBUG"),  EKeys::F9, 0 },
    { TEXT("ToggleFps"),     TEXT("FPS"),             TEXT("DEBUG"),  EKeys::F12, 0 },
    // ---- AUDIO ----
    { TEXT("RadioMute"),   TEXT("RADIO MUTE"),         TEXT("AUDIO"),  EKeys::M, 0 },
    { TEXT("RadioVolDown"),TEXT("RADIO VOLUME DOWN"),  TEXT("AUDIO"),  EKeys::LeftBracket, 0 },
    { TEXT("RadioVolUp"),  TEXT("RADIO VOLUME UP"),    TEXT("AUDIO"),  EKeys::RightBracket, 0 },
};

// A resolved binding: key + modifier combination.
struct FBound
{
    FKey Key;
    uint8 Mods = 0;
};

TArray<born2flap::keybinds::FAction>& MutableCatalog()
{
    static TArray<born2flap::keybinds::FAction> C;
    if (C.Num() == 0)
    {
        C.Reserve(sizeof(DefaultCatalog) / sizeof(DefaultCatalog[0]));
        for (const auto& D : DefaultCatalog)
            C.Add(D);
    }
    return C;
}

// Persisted overrides: action id → resolved binding. Only non-default entries
// live here; Get()/Modifiers() fall back to the catalogue default when absent.
TMap<FString, FBound>& Overrides()
{
    static TMap<FString, FBound> M;
    return M;
}

bool& Loaded()
{
    static bool b = false;
    return b;
}

void LoadIfNeeded()
{
    if (Loaded())
        return;
    Loaded() = true;

    FConfigFile Config;
    Config.Read(PreferencesPath());
    for (const auto& A : MutableCatalog())
    {
        FString Value;
        if (Config.GetString(TEXT("Keybinds"), A.Id, Value) && !Value.IsEmpty())
        {
            FBound B;
            if (born2flap::keybinds::ParseComposite(Value, B.Key, B.Mods))
                Overrides().Add(FString(A.Id), B);
        }
    }
}

// Left/right sides of a modifier pair count as one press.
bool KeyDownEither(FKey Key, const APlayerController* PC)
{
    if (!PC || !Key.IsValid())
        return false;
    if (PC->IsInputKeyDown(Key))
        return true;
    if (Key == EKeys::LeftAlt)        return PC->IsInputKeyDown(EKeys::RightAlt);
    if (Key == EKeys::RightAlt)       return PC->IsInputKeyDown(EKeys::LeftAlt);
    if (Key == EKeys::LeftShift)      return PC->IsInputKeyDown(EKeys::RightShift);
    if (Key == EKeys::RightShift)     return PC->IsInputKeyDown(EKeys::LeftShift);
    if (Key == EKeys::LeftControl)    return PC->IsInputKeyDown(EKeys::RightControl);
    if (Key == EKeys::RightControl)   return PC->IsInputKeyDown(EKeys::LeftControl);
    if (Key == EKeys::LeftCommand)    return PC->IsInputKeyDown(EKeys::RightCommand);
    if (Key == EKeys::RightCommand)   return PC->IsInputKeyDown(EKeys::LeftCommand);
    return false;
}

bool ModsHeld(uint8 Mods, const APlayerController* PC)
{
    if (!PC || Mods == 0)
        return true;
    if ((Mods & born2flap::keybinds::ModCtrl) && !KeyDownEither(EKeys::LeftControl, PC))
        return false;
    if ((Mods & born2flap::keybinds::ModAlt) && !KeyDownEither(EKeys::LeftAlt, PC))
        return false;
    if ((Mods & born2flap::keybinds::ModShift) && !KeyDownEither(EKeys::LeftShift, PC))
        return false;
    if ((Mods & born2flap::keybinds::ModCmd) && !KeyDownEither(EKeys::LeftCommand, PC))
        return false;
    return true;
}

} // namespace

namespace born2flap::keybinds
{

const TArray<FAction>& Catalog()
{
    return MutableCatalog();
}

FKey Get(const TCHAR* Id)
{
    LoadIfNeeded();
    if (const FBound* B = Overrides().Find(FString(Id)))
        return B->Key;
    for (const auto& A : MutableCatalog())
        if (FCString::Stricmp(A.Id, Id) == 0)
            return A.Default;
    return EKeys::Invalid;
}

FKey Get(const FString& Id)
{
    return Get(*Id);
}

uint8 Modifiers(const TCHAR* Id)
{
    LoadIfNeeded();
    if (const FBound* B = Overrides().Find(FString(Id)))
        return B->Mods;
    for (const auto& A : MutableCatalog())
        if (FCString::Stricmp(A.Id, Id) == 0)
            return A.Mods;
    return 0;
}

uint8 Modifiers(const FString& Id)
{
    return Modifiers(*Id);
}

void Set(const TCHAR* Id, FKey Key, uint8 Mods)
{
    LoadIfNeeded();
    if (!Id)
        return;
    bool bKnown = false;
    for (const auto& A : MutableCatalog())
        if (FCString::Stricmp(A.Id, Id) == 0)
        {
            bKnown = true;
            break;
        }
    if (!bKnown)
        return;
    // A modifier combination is meaningless when the key itself is a modifier
    // side (the capture UI would choke on "Alt+LeftAlt"); keep such binds plain.
    if (Key == EKeys::LeftAlt || Key == EKeys::RightAlt ||
        Key == EKeys::LeftShift || Key == EKeys::RightShift ||
        Key == EKeys::LeftControl || Key == EKeys::RightControl ||
        Key == EKeys::LeftCommand || Key == EKeys::RightCommand)
        Mods = 0;
    Overrides().Add(FString(Id), FBound{ Key, Mods });
    // Persist: rewrite the whole [Keybinds] section from the override map.
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.bCanSaveAllSections = true;
    for (const auto& Pair : Overrides())
        Config.SetString(TEXT("Keybinds"), *Pair.Key, *Compose(Pair.Value.Key, Pair.Value.Mods));
    Config.Write(Path);
}

void ResetAll()
{
    LoadIfNeeded();
    Overrides().Reset();
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    // Clear every known key (the section may contain stale keys from older
    // builds); removing the whole section is the cleanest reset.
    Config.Remove(FString(TEXT("Keybinds")));
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.Write(Path);
}

FString DisplayName(FKey Key)
{
    const FString Raw = Key.GetDisplayName().ToString();
    if (Raw.IsEmpty())
        return Key.ToString();
    // Friendly names for the two mouse buttons that act as modifiers/verbs.
    if (Key == EKeys::MiddleMouseButton) return TEXT("MMB");
    if (Key == EKeys::LeftMouseButton)   return TEXT("LMB");
    if (Key == EKeys::RightMouseButton)  return TEXT("RMB");
    if (Key == EKeys::LeftControl)       return TEXT("LCTRL");
    if (Key == EKeys::RightControl)      return TEXT("RCTRL");
    if (Key == EKeys::LeftShift)         return TEXT("LSHIFT");
    if (Key == EKeys::RightShift)        return TEXT("RSHIFT");
    if (Key == EKeys::LeftAlt)           return TEXT("LALT");
    if (Key == EKeys::RightAlt)          return TEXT("RALT");
    if (Key == EKeys::SpaceBar)          return TEXT("SPACE");
    return Raw;
}

FString Compose(FKey Key, uint8 Mods)
{
    if (!Key.IsValid())
        return TEXT("None");
    FString Text;
    if (Mods & ModCtrl)  Text += TEXT("LeftControl+");
    if (Mods & ModAlt)   Text += TEXT("LeftAlt+");
    if (Mods & ModShift) Text += TEXT("LeftShift+");
    if (Mods & ModCmd)   Text += TEXT("LeftCommand+");
    Text += Key.GetFName().ToString();
    return Text;
}

bool ParseComposite(const FString& Text, FKey& OutKey, uint8& OutMods)
{
    OutKey = EKeys::Invalid;
    OutMods = 0;
    if (Text.IsEmpty())
        return false;
    TArray<FString> Tokens;
    Text.ParseIntoArray(Tokens, TEXT("+"), true);
    if (Tokens.Num() == 0)
        return false;
    const FString KeyName = Tokens.Last().TrimStartAndEnd();
    if (!KeyName.Equals(TEXT("None"), ESearchCase::IgnoreCase))
        OutKey = FKey(FName(*KeyName));
    for (int32 I = 0; I < Tokens.Num() - 1; ++I)
    {
        const FString T = Tokens[I].TrimStartAndEnd();
        if (T.Equals(TEXT("Ctrl"), ESearchCase::IgnoreCase) ||
            T.Equals(TEXT("Control"), ESearchCase::IgnoreCase) ||
            T.Equals(TEXT("LeftControl"), ESearchCase::IgnoreCase) ||
            T.Equals(TEXT("RightControl"), ESearchCase::IgnoreCase))
            OutMods |= ModCtrl;
        else if (T.Equals(TEXT("Alt"), ESearchCase::IgnoreCase) ||
                 T.Equals(TEXT("LeftAlt"), ESearchCase::IgnoreCase) ||
                 T.Equals(TEXT("RightAlt"), ESearchCase::IgnoreCase))
            OutMods |= ModAlt;
        else if (T.Equals(TEXT("Shift"), ESearchCase::IgnoreCase) ||
                 T.Equals(TEXT("LeftShift"), ESearchCase::IgnoreCase) ||
                 T.Equals(TEXT("RightShift"), ESearchCase::IgnoreCase))
            OutMods |= ModShift;
        else if (T.Equals(TEXT("Cmd"), ESearchCase::IgnoreCase) ||
                 T.Equals(TEXT("LeftCommand"), ESearchCase::IgnoreCase) ||
                 T.Equals(TEXT("RightCommand"), ESearchCase::IgnoreCase))
            OutMods |= ModCmd;
    }
    // "None" alone is a valid unbind; an invalid key otherwise means garbage.
    return OutKey.IsValid() || KeyName.Equals(TEXT("None"), ESearchCase::IgnoreCase);
}

bool IsDown(const TCHAR* Id, const APlayerController* PC)
{
    if (!PC)
        return false;
    const FKey Key = Get(Id);
    if (!Key.IsValid())
        return false;
    return KeyDownEither(Key, PC) && ModsHeld(Modifiers(Id), PC);
}

bool JustPressed(const TCHAR* Id, const APlayerController* PC)
{
    if (!PC)
        return false;
    const FKey Key = Get(Id);
    if (!Key.IsValid())
        return false;
    return PC->WasInputKeyJustPressed(Key) && ModsHeld(Modifiers(Id), PC);
}

} // namespace born2flap::keybinds