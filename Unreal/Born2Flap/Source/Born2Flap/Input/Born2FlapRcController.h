#pragma once
#include "CoreMinimal.h"
#include "born2flap_rc_calibration.h"

class APlayerController;
struct FBorn2FlapRcPlatform;
class FConfigFile;

// One row in the transmitter overview: every device we know about, merged from
// the persisted "configured controllers" registry and the currently-enumerated
// (physically attached) DirectInput devices. The Brain renders this as a
// selectable device list with a connected / configured badge per row.
struct FBorn2FlapRcDeviceSummary
{
    FString Id;
    FString Name;
    bool bConnected = false;   // physically attached right now (enumerated)
    bool bConfigured = false;  // has a saved calibration/button config
    bool bSelected = false;    // currently the active transmitter
};

// Owns device discovery, per-device calibration and a transmitter-loss gate.
class FBorn2FlapRcController
{
  public:
    FBorn2FlapRcController();
    ~FBorn2FlapRcController();
    void Tick(APlayerController *Player, float Dt);
    bool IsPanelOpen() const { return bPanel; }
    bool IsEnabled() const { return bEnabled; }
    bool IsConnected() const { return bConnected; }
    bool IsArmed() const { return Gate.armed; }
    bool LaunchPressed() const { return bLaunch; }
    bool ResetPressed() const { return bReset; }
    // Physical transmitter channels while connected; the touch/desktop fallback
    // (VirtualChannels) otherwise, so the F3 panel mirrors the real controls.
    const std::array<double, 6> &GetChannels() const { return bConnected ? Channels : VirtualChannels; }
    const std::array<double, 8> &GetRawAxes() const { return RawAxes; }
    const std::array<bool, 8> &GetAvailableAxes() const { return Available; }
    FString GetDeviceName() const { return DeviceName; }
    FString GetStatus() const;
    FString GetInstruction() const;
    FString GetMapping(int32 Channel) const;
    FString GetButtons() const;
    FString GetNotice() const { return Notice; }
    int32 GetStage() const { return Stage; }
    TArray<FString> GetDeviceNames() const;
    // The merged transmitter overview (configured + attached), stable-ordered
    // for the Brain's device list. Selected first, then connected, then
    // configured, then alphabetically by name.
    TArray<FBorn2FlapRcDeviceSummary> GetDeviceOverview() const;
    // Is this device id currently enumerated as attached?
    bool IsDeviceConnected(const FString &Id) const;

    // --- Semantic (Brain/umghaml) action surface ---------------------------
    // Mirrors the keyboard driver (TAB/C/ENTER/X/G/L/K) so the RC panel can be
    // driven by buttons in the UMGHAML control-settings panel too. One code
    // path serves both the native fallback and the Brain-authored panel.
    void TogglePanel();
    void OpenPanel();
    void ClosePanel();
    void NextDevice();
    // Select the device at the given index in GetDeviceOverview() — used by the
    // Brain's device list (index-based, since GUIDs are not a clean action key).
    void SelectDeviceByOverviewIndex(int32 Index);
    // Select a device by its raw id string (the stable identity across ports).
    void SelectDeviceById(const FString &Id);
    void StartCalibration();
    void AdvanceCalibration();
    void CancelCalibration();
    void ToggleEnabled();
    void LearnLaunch();
    void LearnReset();

    // --- tab persistence -----------------------------------------------------
    // The RC workbench tab (STICKS/DEVICE/MAPPING) is persisted in the same
    // RcControllers.ini so it survives menu close AND app relaunch (parity with
    // the flight-desk tab, which lives in GameMode memory).
    int32 GetUiPage() const { return UiPage; }
    void SetUiPage(int32 Page);

    // --- per-channel axis editing (manual, no wizard required) --------------
    // Each of the 6 channels (GAS/ROLL/PITCH/YAW/SPEED/PHASE) can be mapped to a
    // physical axis directly, inverted, or learned from the currently-deflected
    // stick — so the 8-step wizard stays optional.
    FString GetChannelName(int32 Channel) const;
    int32 GetChannelAxis(int32 Channel) const { return Calibration.channels[Channel].axis; }
    bool IsChannelInverted(int32 Channel) const { return Calibration.channels[Channel].inverted; }
    void AssignChannelAxis(int32 Channel, int32 Axis);
    void ToggleChannelInvert(int32 Channel);
    void LearnChannelAxis(int32 Channel);
    // Touch/desktop fallback: feed the live flight controls into the 6-channel
    // abstraction (GAS/ROLL/PITCH/YAW/SPEED/PHASE) so the F3 RC panel shows the
    // touch sticks when no physical transmitter is attached. A live radio wins.
    void SetVirtualChannels(double Throttle, double Roll, double Pitch, double Yaw, double Speed, double Phase);

    FString Notice;

  private:
    TUniquePtr<FBorn2FlapRcPlatform> Platform;
    born2flap::RcCalibration Calibration;
    born2flap::RcSignalGate Gate;
    std::array<double, 6> Channels{};
    std::array<double, 6> VirtualChannels{};
    std::array<double, 8> RawAxes{}, Rest{}, Low{}, High{};
    std::array<bool, 8> Available{};
    std::array<bool, 128> PreviousButtons{};
    FString DeviceId, DeviceName = TEXT("Kein Sender ausgewaehlt"), ConfigPath;
    TArray<FString> PrevDeviceIds;
    // Persisted "configured controllers" registry (parallel id/name lists).
    TArray<FString> ConfiguredIds, ConfiguredNames;
    int32 UiPage = 0;
    float ScanTime = 3;
    int32 Stage = -1, LearnButton = 0, LaunchButton = -1, ResetButton = -1;
    bool bPanel = false, bEnabled = false, bConnected = false, bLaunch = false, bReset = false;
    void SelectDevice(int32 Index);
    void LoadConfiguredList(const FConfigFile &Config);
    void SaveConfiguredList(FConfigFile &Config);
    // Upsert a device into the in-memory registry (dedup by id, keep order).
    void RegisterConfigured(const FString &Id, const FString &Name);
    void LoadCalibration();
    void SaveCalibration();
    // Persist the learned transmitter buttons (START/RESET) independently of a
    // full 5-channel calibration, so a user who only wants to map their buttons
    // does not silently lose them.
    void SaveButtons();
    // Persist device selection + the global enable flag without requiring a
    // valid calibration (used when a freshly plugged transmitter is armed).
    void SaveEnabled();
    // Persist a single channel immediately (partial configs survive a menu
    // close before all 5 channels are assigned; SaveCalibration guards on Valid()).
    void WriteChannel(int32 Channel);
};