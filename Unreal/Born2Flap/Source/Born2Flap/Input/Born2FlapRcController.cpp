#include "Input/Born2FlapRcController.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Widgets/SWindow.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include "born2flap_rc_windows.h"
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"
#endif

struct FBorn2FlapRcPlatform
{
#if PLATFORM_WINDOWS
    born2flap::RcWindowsDevices Devices;
#endif
};
namespace
{
const TCHAR *ChannelNames[] = {TEXT("GAS"), TEXT("ROLL"), TEXT("PITCH"), TEXT("YAW"), TEXT("SPEED"), TEXT("PHASE")};

// DirectInput GUIDs arrive as "{XXXXXXXX-…}" from StringFromGUID2. Braces are
// legal in INI *values* (the exporter quotes them) but FConfigFile strips them
// on import, so a braced GUID used as a *section* name round-trips into a
// brace-less one and silently desyncs LoadCalibration from SaveCalibration —
// the "calibration never persists" bug. Strip them into a stable section key.
FString DeviceSection(const FString &DeviceId)
{
    FString S = DeviceId;
    S.ReplaceInline(TEXT("{"), TEXT(""));
    S.ReplaceInline(TEXT("}"), TEXT(""));
    S.TrimStartAndEndInline();
    return S;
}

// FConfigSection is a TMultiMap: once a file has accumulated duplicate keys,
// Set* only replaces the first match and the duplicates live forever. Remove
// then set so every key stays single-valued.
void SetCleanString(FConfigFile &C, const TCHAR *Section, const TCHAR *Key, const TCHAR *Value)
{
    C.RemoveKeyFromSection(Section, FName(Key));
    C.SetString(Section, Key, Value);
}
void SetCleanInt(FConfigFile &C, const TCHAR *Section, const TCHAR *Key, int64 Value)
{
    C.RemoveKeyFromSection(Section, FName(Key));
    C.SetInt64(Section, Key, Value);
}
void SetCleanDouble(FConfigFile &C, const TCHAR *Section, const TCHAR *Key, double Value)
{
    C.RemoveKeyFromSection(Section, FName(Key));
    C.SetDouble(Section, Key, Value);
}
void SetCleanBool(FConfigFile &C, const TCHAR *Section, const TCHAR *Key, bool Value)
{
    C.RemoveKeyFromSection(Section, FName(Key));
    C.SetBool(Section, Key, Value);
}
}
FBorn2FlapRcController::FBorn2FlapRcController()
{
    Platform = MakeUnique<FBorn2FlapRcPlatform>();

    // Per-user settings live OUTSIDE the project tree so they survive editor
    // recompiles and, in a packaged Steam build, Steam updates. UE's
    // ProjectSavedDir() maps to <project>/Saved/ in development (wiped by a
    // clean rebuild) but resolves into the per-user %LOCALAPPDATA%/<game>/Saved/
    // when packaged. To be robust in BOTH, we write to the user-settings dir
    // now and keep the old project-Saved location as a one-time read fallback
    // (migration), so nobody has to recalibrate after this change.
    FString UserRoot = FPlatformProcess::UserSettingsDir();
    if (UserRoot.IsEmpty())
        UserRoot = FPaths::ProjectSavedDir();
    ConfigPath = UserRoot / TEXT("Born2Flap") / TEXT("Config") / TEXT("RcControllers.ini");
    const FString LegacyPath = FPaths::ProjectSavedDir() / TEXT("Config") / TEXT("RcControllers.ini");

    IFileManager& FM = IFileManager::Get();
    FM.MakeDirectory(*FPaths::GetPath(ConfigPath), true);
    if (!FM.FileExists(*ConfigPath) && FM.FileExists(*LegacyPath))
        FM.Copy(*ConfigPath, *LegacyPath);

    FConfigFile Config;
    Config.Read(ConfigPath);
    Config.GetString(TEXT("Selection"), TEXT("Device"), DeviceId);
    Config.GetBool(TEXT("Selection"), TEXT("Enabled"), bEnabled);
    LoadCalibration();
}
FBorn2FlapRcController::~FBorn2FlapRcController() = default;
void FBorn2FlapRcController::SetVirtualChannels(double Throttle, double Roll, double Pitch, double Yaw, double Speed, double Phase)
{
    VirtualChannels[0] = std::clamp(Throttle, 0.0, 1.0);
    VirtualChannels[1] = std::clamp(Roll, -1.0, 1.0);
    VirtualChannels[2] = std::clamp(Pitch, -1.0, 1.0);
    VirtualChannels[3] = std::clamp(Yaw, -1.0, 1.0);
    // Centred -1..1 like a physical knob (the pawn maps *2-1 the other way).
    VirtualChannels[4] = std::clamp(Speed * 2.0 - 1.0, -1.0, 1.0);
    VirtualChannels[5] = std::clamp(Phase * 2.0 - 1.0, -1.0, 1.0);
}
void FBorn2FlapRcController::LoadCalibration()
{
    Calibration = {};
    LaunchButton = ResetButton = -1;
    FConfigFile Config;
    Config.Read(ConfigPath);
    const FString Section = DeviceSection(DeviceId);
    for (int32 I = 0; I < 6; ++I)
    {
        auto &C = Calibration.channels[I];
        const FString Prefix = FString::Printf(TEXT("Channel%d"), I);
        Config.GetInt(*Section, *(Prefix + TEXT("Axis")), C.axis);
        Config.GetDouble(*Section, *(Prefix + TEXT("Low")), C.low);
        Config.GetDouble(*Section, *(Prefix + TEXT("Centre")), C.centre);
        Config.GetDouble(*Section, *(Prefix + TEXT("High")), C.high);
        Config.GetBool(*Section, *(Prefix + TEXT("Invert")), C.inverted);
    }
    Config.GetInt(*Section, TEXT("LaunchButton"), LaunchButton);
    Config.GetInt(*Section, TEXT("ResetButton"), ResetButton);
    if (LaunchButton < -1 || LaunchButton >= 128)
        LaunchButton = -1;
    if (ResetButton < -1 || ResetButton >= 128)
        ResetButton = -1;
    Gate.armed = false;
}
void FBorn2FlapRcController::SaveCalibration()
{
    if (!Calibration.Valid())
        return;
    FConfigFile Config;
    Config.Read(ConfigPath);
    Config.bCanSaveAllSections = true;
    SetCleanString(Config, TEXT("Selection"), TEXT("Device"), *DeviceId);
    SetCleanBool(Config, TEXT("Selection"), TEXT("Enabled"), bEnabled);
    const FString Section = DeviceSection(DeviceId);
    for (int32 I = 0; I < 6; ++I)
    {
        const auto &C = Calibration.channels[I];
        const FString Prefix = FString::Printf(TEXT("Channel%d"), I);
        SetCleanInt(Config, *Section, *(Prefix + TEXT("Axis")), C.axis);
        SetCleanDouble(Config, *Section, *(Prefix + TEXT("Low")), C.low);
        SetCleanDouble(Config, *Section, *(Prefix + TEXT("Centre")), C.centre);
        SetCleanDouble(Config, *Section, *(Prefix + TEXT("High")), C.high);
        SetCleanBool(Config, *Section, *(Prefix + TEXT("Invert")), C.inverted);
    }
    SetCleanInt(Config, *Section, TEXT("LaunchButton"), LaunchButton);
    SetCleanInt(Config, *Section, TEXT("ResetButton"), ResetButton);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(ConfigPath), true);
    Config.Write(ConfigPath);
    UE_LOG(LogTemp, Display, TEXT("RcCalibration saved device=%s enabled=%d"), *DeviceName, bEnabled);
}
void FBorn2FlapRcController::SaveButtons()
{
    FConfigFile Config;
    Config.Read(ConfigPath);
    Config.bCanSaveAllSections = true;
    const FString Section = DeviceSection(DeviceId);
    SetCleanInt(Config, *Section, TEXT("LaunchButton"), LaunchButton);
    SetCleanInt(Config, *Section, TEXT("ResetButton"), ResetButton);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(ConfigPath), true);
    Config.Write(ConfigPath);
}
void FBorn2FlapRcController::SaveEnabled()
{
    FConfigFile Config;
    Config.Read(ConfigPath);
    Config.bCanSaveAllSections = true;
    SetCleanString(Config, TEXT("Selection"), TEXT("Device"), *DeviceId);
    SetCleanBool(Config, TEXT("Selection"), TEXT("Enabled"), bEnabled);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(ConfigPath), true);
    Config.Write(ConfigPath);
}
void FBorn2FlapRcController::SelectDevice(int32 Index)
{
#if PLATFORM_WINDOWS
    auto &D = Platform->Devices;
    if (Index < 0 || Index >= int32(D.devices.size()) || !GEngine || !GEngine->GameViewport)
        return;
    auto Window = GEngine->GameViewport->GetWindow();
    if (!Window.IsValid() || !Window->GetNativeWindow().IsValid())
        return;
    const auto Info = D.devices[Index];
    DeviceId = Info.id.c_str();
    DeviceName = Info.name.c_str();
    bConnected = D.Open(Info, static_cast<HWND>(Window->GetNativeWindow()->GetOSWindowHandle()));
    Available = D.available;
    PreviousButtons = D.buttons;
    Stage = -1;
    LearnButton = 0;
    LoadCalibration();
    // Persist the device selection immediately so a reconnect (or a device whose
    // HID id changes across ports/boots) re-selects this transmitter even before
    // a (re)calibration has been stored. This is what made the RC require a
    // fresh calibration every launch.
    FConfigFile Config;
    Config.Read(ConfigPath);
    Config.bCanSaveAllSections = true;
    SetCleanString(Config, TEXT("Selection"), TEXT("Device"), *DeviceId);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(ConfigPath), true);
    Config.Write(ConfigPath);
    UE_LOG(LogTemp, Display, TEXT("RcDevice selected=%s connected=%d id=%s"), *DeviceName, bConnected, *DeviceId);
#endif
}
void FBorn2FlapRcController::AdvanceCalibration()
{
    if (!bConnected)
        return;
    Notice.Empty();
    if (Stage == 0)
    {
        Rest = Low = High = RawAxes;
        Stage = 1;
    }
    else if (Stage == 1)
    {
        int32 Count = 0;
        for (int32 I = 0; I < 8; ++I)
            Count += Available[I] && High[I] - Low[I] >= .2;
        if (Count < 6)
            Notice = TEXT("Mindestens sechs Achsen voll bewegen; dann WEITER.");
        else
            Stage = 2;
    }
    else if (Stage >= 2 && Stage <= 7)
    {
        int32 Best = -1;
        double Peak = .3, Second = 0;
        for (int32 Axis = 0; Axis < 8; ++Axis)
        {
            bool Used = false;
            for (int32 C = 0; C < Stage - 2; ++C)
                Used |= Calibration.channels[C].axis == Axis;
            if (Used || !Available[Axis] || High[Axis] - Low[Axis] < .2)
                continue;
            const double Delta = FMath::Abs(RawAxes[Axis] - Rest[Axis]) / (High[Axis] - Low[Axis]);
            if (Delta > Peak)
            {
                Second = Best >= 0 ? Peak : Second;
                Peak = Delta;
                Best = Axis;
            }
            else
                Second = FMath::Max(Second, Delta);
        }
        if (Best < 0 || Second > Peak * .65)
        {
            Notice = TEXT("Nur den angezeigten Kanal auslenken. Andere Knueppel neutral / Gas unten.");
            return;
        }
        auto &C = Calibration.channels[Stage - 2];
        C = {Best, Low[Best], Rest[Best], High[Best], RawAxes[Best] < Rest[Best], .025};
        if (!C.Valid(Stage == 2))
        {
            Notice = TEXT("Neutralpunkt ungueltig. ABBRECHEN, dann QUICK SETUP neu starten.");
            return;
        }
        ++Stage;
        if (Stage == 8 && Calibration.Valid())
        {
            Stage = -1;
            bEnabled = true;
            SaveCalibration();
            Notice = TEXT("Gespeichert. Gas auf Minimum, dann Menue schliessen und starten.");
        }
    }
}
void FBorn2FlapRcController::TogglePanel()
{
    bPanel = !bPanel;
    Gate.armed = false;
}
void FBorn2FlapRcController::OpenPanel()
{
    bPanel = true;
    Gate.armed = false;
}
void FBorn2FlapRcController::ClosePanel()
{
    bPanel = false;
}
void FBorn2FlapRcController::NextDevice()
{
#if PLATFORM_WINDOWS
    auto &D = Platform->Devices;
    if (D.devices.empty())
        return;
    int32 Next = 0;
    for (int32 I = 0; I < int32(D.devices.size()); ++I)
        if (DeviceId == D.devices[I].id.c_str())
            Next = (I + 1) % int32(D.devices.size());
    bEnabled = false;
    SelectDevice(Next);
    Notice.Empty();
#endif
}
void FBorn2FlapRcController::StartCalibration()
{
    if (!bConnected)
    {
        Notice = TEXT("Kein Sender verbunden.");
        return;
    }
    Stage = 0;
    Calibration = {};
    Gate.armed = false;
    LearnButton = 0;
    Notice.Empty();
}
void FBorn2FlapRcController::CancelCalibration()
{
    Stage = -1;
    LearnButton = 0;
    LoadCalibration();
    Notice.Empty();
}
void FBorn2FlapRcController::ToggleEnabled()
{
    if (Calibration.Valid())
    {
        bEnabled = !bEnabled;
        SaveCalibration();
    }
    else
        Notice = TEXT("Zuerst mit START die Kanaele kalibrieren.");
}
void FBorn2FlapRcController::LearnLaunch()
{
    if (!bConnected)
    {
        Notice = TEXT("Kein Sender verbunden.");
        return;
    }
    LearnButton = 1;
}
void FBorn2FlapRcController::LearnReset()
{
    if (!bConnected)
    {
        Notice = TEXT("Kein Sender verbunden.");
        return;
    }
    LearnButton = 2;
}
TArray<FString> FBorn2FlapRcController::GetDeviceNames() const
{
    TArray<FString> Out;
#if PLATFORM_WINDOWS
    for (const auto &D : Platform->Devices.devices)
        Out.Add(FString(D.name.c_str()));
#endif
    return Out;
}
void FBorn2FlapRcController::Tick(APlayerController *Player, float Dt)
{
    bLaunch = bReset = false;
    if (!Player)
        return;
    // F3 is now owned by ABorn2FlapGameMode (it opens the fullscreen menu on
    // SETTINGS → CONTROL SETTINGS). The standalone bPanel toggle is retired so
    // the RC panel is not drawn twice.
#if PLATFORM_WINDOWS
    auto &D = Platform->Devices;
    const bool WasConnected = bConnected;
    bConnected = D.Poll();
    ScanTime += Dt;
    if (ScanTime > 2)
    {
        ScanTime = 0;
        D.Scan();
        TArray<FString> Present;
        for (const auto &Dev : D.devices)
            Present.Add(FString(Dev.id.c_str()));
        bool bAutoEnabled = false;
        if (!bConnected)
        {
            // 1) Prefer the remembered transmitter — the one already set up as
            //    the RC controller — re-selecting it the moment it (re)appears.
            for (int32 I = 0; I < Present.Num(); ++I)
                if (DeviceId == Present[I])
                {
                    SelectDevice(I);
                    bAutoEnabled = true;
                    break;
                }
        }
        if (!bConnected)
        {
            // 2) Otherwise a freshly plugged USB transmitter is selected
            //    automatically (its id was not present in the previous scan).
            for (int32 I = 0; I < Present.Num(); ++I)
                if (!PrevDeviceIds.Contains(Present[I]))
                {
                    SelectDevice(I);
                    bAutoEnabled = true;
                    break;
                }
        }
        if (!bConnected && DeviceId.IsEmpty() && Present.Num() > 0)
        {
            // 3) First launch with no remembered device: take the first one.
            SelectDevice(0);
            bAutoEnabled = true;
        }
        // A freshly connected transmitter is armed only when its calibration is
        // already known; otherwise it stays disabled until the user calibrates.
        if (bAutoEnabled && bConnected)
        {
            bEnabled = Calibration.Valid();
            SaveEnabled();
        }
        PrevDeviceIds = MoveTemp(Present);
    }
    if (bConnected)
    {
        RawAxes = D.axes;
        Available = D.available;
        if (!WasConnected)
            PreviousButtons = D.buttons;
    }
    if (bPanel)
    {
        if (Player->WasInputKeyJustPressed(EKeys::Tab))
            NextDevice();
        if (Player->WasInputKeyJustPressed(EKeys::C))
            StartCalibration();
        if (Player->WasInputKeyJustPressed(EKeys::X))
            CancelCalibration();
        if (Player->WasInputKeyJustPressed(EKeys::Enter))
            AdvanceCalibration();
        if (Player->WasInputKeyJustPressed(EKeys::G) && Stage < 0)
            ToggleEnabled();
        if (Stage < 0 && Calibration.Valid())
        {
            if (Player->WasInputKeyJustPressed(EKeys::L))
                LearnLaunch();
            if (Player->WasInputKeyJustPressed(EKeys::K))
                LearnReset();
        }
    }
    if (Stage == 1 && bConnected)
        for (int32 I = 0; I < 8; ++I)
        {
            Low[I] = FMath::Min(Low[I], RawAxes[I]);
            High[I] = FMath::Max(High[I], RawAxes[I]);
        }
    bool MappedAxesPresent = Calibration.Valid();
    if (MappedAxesPresent)
        for (const auto &C : Calibration.channels)
            MappedAxesPresent &= Available[C.axis];
    Channels = Gate.Filter(bEnabled && bConnected && MappedAxesPresent && !bPanel && Stage < 0 && FApp::HasFocus(),
                           Calibration.Map(RawAxes));
    if (bConnected)
        for (int32 I = 0; I < 128; ++I)
        {
            if (!D.buttons[I] || PreviousButtons[I])
                continue;
            if (bPanel && LearnButton)
            {
                if ((LearnButton == 1 && I == ResetButton) || (LearnButton == 2 && I == LaunchButton))
                    Notice = TEXT("Dieser Taster ist schon belegt. Einen anderen Taster druecken.");
                else
                {
                    (LearnButton == 1 ? LaunchButton : ResetButton) = I;
                    LearnButton = 0;
                    SaveButtons();
                    Notice = TEXT("Taster gespeichert.");
                }
            }
            else if (Gate.armed && !bPanel)
            {
                bLaunch |= I == LaunchButton;
                bReset |= I == ResetButton;
            }
        }
    PreviousButtons = D.buttons;
    if (WasConnected && !bConnected)
        UE_LOG(LogTemp, Warning, TEXT("RcDevice lost: throttle and sticks neutral; reconnect requires low throttle"));
#else
    Notice = TEXT("USB-Sender derzeit unter Windows verfuegbar. Tastatur bleibt aktiv.");
#endif
}
FString FBorn2FlapRcController::GetStatus() const
{
    if (!bEnabled)
        return TEXT("TASTATUR  |  RC deaktiviert");
    if (!bConnected)
        return TEXT("RC VERBINDUNG FEHLT  |  Gas aus");
    if (!Calibration.Valid())
        return TEXT("RC KALIBRIEREN  |  QUICK SETUP");
    if (!Gate.armed)
        return TEXT("RC BEREIT  |  Gas auf Minimum");
    return TEXT("RC AKTIV  |  ") + DeviceName;
}
FString FBorn2FlapRcController::GetInstruction() const
{
    if (LearnButton)
        return LearnButton == 1 ? TEXT("Jetzt den Sender-Taster fuer HANDSTART druecken.")
                                : TEXT("Jetzt den Sender-Taster fuer RESET druecken.");
    if (Stage == 0)
        return TEXT("1/8  Gas ganz unten, alle anderen Knueppel neutral. WEITER.");
    if (Stage == 1)
        return TEXT("2/8  Alle Knoepfe bis an beide Anschlaege bewegen. Danach WEITER.");
    if (Stage >= 2)
    {
        const TCHAR *Actions[] = {TEXT("Gas auf VOLL"), TEXT("Roll nach RECHTS"),
                                  TEXT("Hoehenruder ZIEHEN (Nase hoch)"), TEXT("Seitenruder nach RECHTS"),
                                  TEXT("Schlag-Geschwindigkeit auf VOLL"), TEXT("Phasen-Verschiebung auf VOLL")};
        return FString::Printf(TEXT("%d/8  Nur %s halten. WEITER."), Stage + 1, Actions[Stage - 2]);
    }
    return TEXT("USB-Sender im Joystick-Modus verbinden; NEXT DEVICE waehlt das Geraet, QUICK SETUP kalibriert.");
}
FString FBorn2FlapRcController::GetMapping(int32 Channel) const
{
    const auto &C = Calibration.channels[Channel];
    return C.Valid(Channel == 0) ? FString::Printf(TEXT("%s: Achse %d%s"), ChannelNames[Channel], C.axis + 1,
                                                   C.inverted ? TEXT(" invertiert") : TEXT(""))
                                 : FString::Printf(TEXT("%s: nicht zugeordnet"), ChannelNames[Channel]);
}
FString FBorn2FlapRcController::GetButtons() const
{
    return FString::Printf(TEXT("Sender-Taster: START %s   RESET %s  |  LEARN START / LEARN RESET"),
                           LaunchButton >= 0 ? *FString::FromInt(LaunchButton + 1) : TEXT("--"),
                           ResetButton >= 0 ? *FString::FromInt(ResetButton + 1) : TEXT("--"));
}
FString FBorn2FlapRcController::GetChannelName(int32 Channel) const
{
    return (Channel >= 0 && Channel < 6) ? FString(ChannelNames[Channel]) : FString();
}
void FBorn2FlapRcController::WriteChannel(int32 Channel)
{
    if (Channel < 0 || Channel >= 6)
        return;
    const auto &C = Calibration.channels[Channel];
    const FString Prefix = FString::Printf(TEXT("Channel%d"), Channel);
    FConfigFile Config;
    Config.Read(ConfigPath);
    Config.bCanSaveAllSections = true;
    const FString Section = DeviceSection(DeviceId);
    SetCleanInt(Config, *Section, *(Prefix + TEXT("Axis")), C.axis);
    SetCleanDouble(Config, *Section, *(Prefix + TEXT("Low")), C.low);
    SetCleanDouble(Config, *Section, *(Prefix + TEXT("Centre")), C.centre);
    SetCleanDouble(Config, *Section, *(Prefix + TEXT("High")), C.high);
    SetCleanBool(Config, *Section, *(Prefix + TEXT("Invert")), C.inverted);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(ConfigPath), true);
    Config.Write(ConfigPath);
}
void FBorn2FlapRcController::AssignChannelAxis(int32 Channel, int32 Axis)
{
    if (Channel < 0 || Channel >= 6)
        return;
    if (Axis < 0 || Axis >= 8)
    {
        Calibration.channels[Channel] = {};
        WriteChannel(Channel);
        bEnabled = false;
        Notice = FString::Printf(TEXT("%s nicht zugeordnet."), *GetChannelName(Channel));
        return;
    }
    for (int32 C = 0; C < 6; ++C)
        if (C != Channel && Calibration.channels[C].axis == Axis)
        {
            Notice = FString::Printf(TEXT("Achse %d ist schon %s zugeordnet."), Axis + 1, *GetChannelName(C));
            return;
        }
    auto &C = Calibration.channels[Channel];
    // Prefer the ranges captured by the wizard's sweep when present, otherwise
    // the DirectInput [0..1] neutral-at-0.5 default is already exactly right.
    const bool bRanged = Available[Axis] && (High[Axis] - Low[Axis] >= .2);
    const double Lo = bRanged ? Low[Axis] : 0.0;
    const double Hi = bRanged ? High[Axis] : 1.0;
    const double Ce = bRanged ? Rest[Axis] : 0.5;
    C = {Axis, Lo, Ce, Hi, C.inverted, C.deadzone};
    WriteChannel(Channel);
    if (Calibration.Valid())
    {
        bEnabled = true;
        FConfigFile Config;
        Config.Read(ConfigPath);
        Config.bCanSaveAllSections = true;
        SetCleanString(Config, TEXT("Selection"), TEXT("Device"), *DeviceId);
        SetCleanBool(Config, TEXT("Selection"), TEXT("Enabled"), bEnabled);
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(ConfigPath), true);
        Config.Write(ConfigPath);
        Notice = TEXT("Sender bereit.");
    }
    else
        Notice = TEXT("Alle 6 Kanäle zuordnen — dann wird der Sender aktiv.");
}
void FBorn2FlapRcController::ToggleChannelInvert(int32 Channel)
{
    if (Channel < 0 || Channel >= 6)
        return;
    Calibration.channels[Channel].inverted = !Calibration.channels[Channel].inverted;
    WriteChannel(Channel);
    Notice = FString::Printf(TEXT("%s %s."), *GetChannelName(Channel),
                             Calibration.channels[Channel].inverted ? TEXT("invertiert") : TEXT("normal"));
}
void FBorn2FlapRcController::LearnChannelAxis(int32 Channel)
{
    if (!bConnected)
    {
        Notice = TEXT("Kein Sender verbunden.");
        return;
    }
    if (Channel < 0 || Channel >= 6)
        return;
    // Pick the most-deflected, still-unassigned axis. The user holds the stick
    // for this channel at full deflection and clicks LEARN.
    int32 Best = -1;
    double Peak = 0.15;
    for (int32 Axis = 0; Axis < 8; ++Axis)
    {
        bool Used = false;
        for (int32 C = 0; C < 6; ++C)
            if (C != Channel && Calibration.channels[C].axis == Axis)
                Used = true;
        if (Used || !Available[Axis])
            continue;
        const double Delta = FMath::Abs(RawAxes[Axis] - 0.5);
        if (Delta > Peak)
        {
            Peak = Delta;
            Best = Axis;
        }
    }
    if (Best < 0)
    {
        Notice = FString::Printf(TEXT("%s: Knueppel bis zum Anschlag halten und LERNEN klicken."), *GetChannelName(Channel));
        return;
    }
    AssignChannelAxis(Channel, Best);
}