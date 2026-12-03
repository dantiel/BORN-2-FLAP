#pragma once
// Born2FlapUIBridge.h — the game-loop "tick wiring" for react-native-umg.
//
// This actor is the process-boundary connection between the Ruby Brain (which
// writes NDJSON op frames — see Born2FlapTransport.h) and the UMG host
// (UBorn2FlapUIRenderer). Every tick it tails a frame source (a file/FIFO that
// the Brain writes to) and applies each complete newline-delimited frame:
//
//   Ruby Brain ── NDJSON file/FIFO ──▶ tick tail ──▶ Renderer::ApplyOpsJson
//
// The transport *medium* is deliberately abstract: the Brain can be launched
// as a child process (BrainCommand) writing to the same file, or run out-of-
// band. The framing itself is the dependency-free Born2FlapTransport.h
// contract, proven headlessly by Tools/umg_transport_test.cpp.
//
// BRAIN-REQUIRED: the game must always run with the Ruby Brain attached —
// the Brain is the single UI host (UMGHAML authoring). The native C++ UI
// actors (Born2FlapMenu, Born2FlapFlightHUD, Born2FlapFlightSettings,
// Born2FlapPoiOverlay, Born2FlapRadioHUD) are DEPRECATED fallbacks kept only
// as a safety net while the Brain process is being launched.
//
// Configure via command line (the Brain command defaults to the staged /
// repo script bin/umghaml_brain, so these are dev overrides only):
//   -B2FUIFile=/path/frames.ndjson     (override: the frame source to tail)
//   -B2FUIBrain="ruby bin/transport_demo /path/frames.ndjson"  (override)
// Or set the matching UPROPERTYs in the editor / spawned instance.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "UI/Born2FlapMrubyHost.h"
#include "Born2FlapUIBridge.generated.h"

class IFileHandle;
class UBorn2FlapUIRenderer;
class FJsonObject;
class FJsonValue;

UCLASS()
class BORN2FLAP_API ABorn2FlapUIBridge : public AActor
{
    GENERATED_BODY()

public:
    ABorn2FlapUIBridge();

    // The NDJSON frame source to tail (a regular file or a named FIFO).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI Bridge")
    FString FilePath;

    // Optional: launch the Ruby Brain as a child process. The command is split
    // on the first space into (executable, arguments); the Brain is expected
    // to write NDJSON frames to FilePath.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI Bridge")
    FString BrainCommand;

    // The reverse channel: every tick we write one JSON telemetry line here
    // (overwrite-per-tick) so the Ruby Brain can author the live cockpit.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI Bridge")
    FString TelemetryPath;

    // True once the Ruby Brain is attached. On iOS that means the in-process
    // mruby VM (Born2FlapMrubyHost); elsewhere it means the child Ruby process.
    // The UMGHAML authoring path is then the single UI host. When this is false
    // the game is running WITHOUT its Brain — an error state; the native C++
    // cockpit fallback (DEPRECATED) is the only thing keeping UI alive.
    bool IsBrainActive() const
    {
#if PLATFORM_IOS || PLATFORM_ANDROID
        return MrubyHost.IsActive();
#else
        return BrainProcess.IsValid();
#endif
    }

    // Semantic component action from the Brain-authored renderer (a button /
    // slider / select). Forwarded to the GameMode's central handler so game
    // logic stays in C++ — the Brain is a stateless renderer of telemetry.
    UFUNCTION()
    void HandleAction(const FString& Action, float Value, const FString& Text);

    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    // Force an immediate telemetry write, bypassing the same-as-last-frame
    // dedup. Used to stamp `loading:true` into the telemetry file just before
    // OpenLevel so a freshly-spawned Brain on the destination map renders
    // nothing while the movie player still covers the viewport — no menu flash
    // bleeding through over the loading screen.
    void ForceTelemetry();

    // Remove the Brain-authored UMG host from the viewport immediately. Called
    // right before OpenLevel so the menu cannot linger across the level travel
    // and flash over the destination map; EndPlay re-invokes it as a safety net
    // (the call is idempotent).
    void CloseRenderer();

private:
    void RunUITest(float DeltaSeconds);
    float UITestElapsed=0;
    int32 UITestStage=0;
    bool bUITestPassed=true;
    void OpenSource();
    void SpawnBrain();
    void DrainSource();
    void WriteTelemetry();
    FString BuildTelemetryJson();
    void ApplyFrame(const TArray<uint8>& Bytes);
    void ApplyFrameBuffer(const TArray<uint8>& Bytes);
    void DispatchCommand(const FJsonObject& Cmd);
    FString ResolveBrainRoot() const;

    UPROPERTY() TObjectPtr<UBorn2FlapUIRenderer> Renderer;
    IFileHandle* FileHandle = nullptr;
    int64 FileOffset = 0;
    int64 TelemetryWrites=0, AppliedFrames=0, SampleWrites=0, SampleFrames=0;
    double MaxBridgeMs=0;
    double NextTelemetryTime = 0;
    FString LastTelemetryJson;
    int64 NextEventId = 1;
    TArray<TSharedPtr<FJsonValue>> PendingEvents;
    FProcHandle BrainProcess;
    FBorn2FlapMrubyHost MrubyHost;

#if PLATFORM_WINDOWS
    // Windows Job Object (KILL_ON_JOB_CLOSE) that ties the Ruby Brain's
    // lifetime to this process. Held for the actor's lifetime; if the
    // editor/game dies without running EndPlay (crash, task-kill, Alt+F4),
    // the OS closes the handle and kills the Brain — preventing a permanent
    // ruby.exe from accumulating per session and exhausting RAM.
    void* BrainJob = nullptr;
#endif

    TArray<uint8> LineBuffer;
};