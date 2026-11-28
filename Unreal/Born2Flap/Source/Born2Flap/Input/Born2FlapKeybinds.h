#pragma once
// Born2FlapKeybinds.h — the rebindable key-action registry.
//
// Every in-game hotkey (flight controls, camera, debug toggles, menu, radio)
// lives here as a named action with a default FKey. The bindings are persisted
// to Config/FlightPreferences.ini under [Keybinds] and read through one entry
// point, so the SETTINGS → KEY BINDINGS page and the runtime input polling
// share a single source of truth.

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

class APlayerController;

namespace born2flap::keybinds
{

// Modifier bit flags for key combinations (checkboxes on the settings page).
constexpr uint8 ModCtrl = 1;
constexpr uint8 ModAlt  = 2;
constexpr uint8 ModShift = 4;
constexpr uint8 ModCmd  = 8;

struct FAction
{
    const TCHAR* Id;       // stable semantic id + config key (e.g. "Throttle")
    const TCHAR* Label;    // settings-page display label
    const TCHAR* Category; // settings-page grouping header
    FKey Default;          // factory default binding
    uint8 Mods;            // factory default modifier flags (0 = plain key)
};

// The full bindable action catalog, in display order.
const TArray<FAction>& Catalog();

// Current binding for an action (loads persisted overrides once, lazily).
FKey Get(const TCHAR* Id);
FKey Get(const FString& Id);

// Modifier flags of the current binding for an action (0 = plain key).
uint8 Modifiers(const TCHAR* Id);
uint8 Modifiers(const FString& Id);

// Rebind an action (optionally as a modifier combination) and persist.
// Key may be EKeys::Invalid to unbind a mode modifier (e.g. walk key "NONE").
void Set(const TCHAR* Id, FKey Key, uint8 Mods = 0);

// Restore every action to its factory default and persist.
void ResetAll();

// Human-readable key name for the settings page ("W", "Space Bar", "MMB"…).
FString DisplayName(FKey Key);

// Serialise a binding as the ini form ("LeftAlt+R", "R", "None").
FString Compose(FKey Key, uint8 Mods);

// Parse the ini form back ("LeftAlt+R" / "R" / "None" / "LeftControl+LeftShift+W").
// Returns false when the string holds no usable key.
bool ParseComposite(const FString& Text, FKey& OutKey, uint8& OutMods);

// True while the action's key AND its modifier combination are held.
// Left/right sides of Alt/Ctrl/Shift count as one; a plain action (no
// modifiers) is down whenever its key is down, whatever else is held.
bool IsDown(const TCHAR* Id, const APlayerController* PC);

// Edge flavour of IsDown: the action's key was just pressed with its
// modifier combination held at that moment.
bool JustPressed(const TCHAR* Id, const APlayerController* PC);

} // namespace born2flap::keybinds