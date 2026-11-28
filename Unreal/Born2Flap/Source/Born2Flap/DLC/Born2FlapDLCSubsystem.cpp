#include "DLC/Born2FlapDLCSubsystem.h"

#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "IPlatformFilePak.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"
#include "Dom/JsonObject.h"

// Chunk-id <-> world mapping. Must match Tools/create_dlc_chunks.py and the
// $dlcChunks table in Tools/build-android.ps1. Shiomori is chunk 0 (base), so
// it is intentionally absent here — it is never downloaded.
const UBorn2FlapDLCSubsystem::FWorldChunk UBorn2FlapDLCSubsystem::WorldChunks[] = {
    { TEXT("Murex"), 1 },
    { TEXT("NeonAbyss"), 2 },
    { TEXT("Ravenstonefield"), 3 },
    { TEXT("Yunsha"), 4 },
};

void UBorn2FlapDLCSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    MountAllDownloadedChunks();
    // Fetch the release manifest up front (async) so the world-select UI knows
    // the DOWNLOAD/UPDATE state immediately instead of only after the first
    // download click. Failure surfaces through ManifestError (a red banner).
    FetchManifest();
}

void UBorn2FlapDLCSubsystem::Deinitialize()
{
    Super::Deinitialize();
}

bool UBorn2FlapDLCSubsystem::IsWorldAvailable(FName WorldName) const
{
    if (FindChunkId(WorldName) == 0)
    {
        return true; // base game world
    }
    if (!FPaths::FileExists(GetDLCFileName(WorldName)))
    {
        return false;
    }
    // Have the file. If the manifest is loaded, require the version to match;
    // otherwise the local copy is treated as authoritative.
    if (bManifestLoaded)
    {
        if (const FWorldManifestEntry* Entry = Manifest.Find(WorldName))
        {
            return IsVersionCurrent(WorldName, *Entry);
        }
    }
    return true;
}

bool UBorn2FlapDLCSubsystem::IsWorldDownloading(FName WorldName) const
{
    return Downloading.Contains(WorldName);
}

bool UBorn2FlapDLCSubsystem::IsDlcWorld(FName WorldName) const
{
    return FindChunkId(WorldName) != 0;
}

bool UBorn2FlapDLCSubsystem::IsWorldInstalled(FName WorldName) const
{
    if (FindChunkId(WorldName) == 0)
    {
        return true; // base game world
    }
    return FPaths::FileExists(GetDLCFileName(WorldName));
}

bool UBorn2FlapDLCSubsystem::IsUpdateAvailable(FName WorldName) const
{
    if (FindChunkId(WorldName) == 0 || !FPaths::FileExists(GetDLCFileName(WorldName)) || !bManifestLoaded)
    {
        return false;
    }
    if (const FWorldManifestEntry* Entry = Manifest.Find(WorldName))
    {
        return !IsVersionCurrent(WorldName, *Entry);
    }
    return false;
}

void UBorn2FlapDLCSubsystem::GetDownloadProgress(FName WorldName, float& OutProgress, int64& OutReceived, int64& OutTotal) const
{
    OutReceived = DownloadReceived.FindRef(WorldName);
    OutTotal = DownloadTotal.FindRef(WorldName);
    OutProgress = (OutTotal > 0) ? FMath::Clamp((float)OutReceived / (float)OutTotal, 0.f, 1.f) : 0.f;
}

FString UBorn2FlapDLCSubsystem::GetDownloadError(FName WorldName) const
{
    return DownloadErrors.FindRef(WorldName);
}

FString UBorn2FlapDLCSubsystem::GetManifestError() const
{
    return ManifestError;
}

FString UBorn2FlapDLCSubsystem::GetWorldVersion(FName WorldName) const
{
    if (const FWorldManifestEntry* Entry = Manifest.Find(WorldName))
    {
        return Entry->WorldVersion;
    }
    return FString();
}

void UBorn2FlapDLCSubsystem::RequestWorldDownload(FName WorldName)
{
    if (FindChunkId(WorldName) == 0)
    {
        OnDownloadComplete.Broadcast(WorldName, true);
        return;
    }
    if (Downloading.Contains(WorldName))
    {
        return;
    }
    Downloading.Add(WorldName);

    if (!bManifestLoaded)
    {
        PendingRequests.AddUnique(WorldName);
        FetchManifest();
        return;
    }

    StartDownload(WorldName);
}

void UBorn2FlapDLCSubsystem::FetchManifest()
{
    if (bManifestLoading)
    {
        return;
    }
    bManifestLoading = true;

    const FString URL = GetManifestURL();
    TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
    Request->SetURL(URL);
    Request->SetVerb(TEXT("GET"));
    Request->SetTimeout(30.0f);
    Request->OnProcessRequestComplete().BindUObject(this, &UBorn2FlapDLCSubsystem::OnManifestFetched);
    Request->ProcessRequest();

    UE_LOG(LogTemp, Log, TEXT("DLC: fetching manifest from %s"), *URL);
}

void UBorn2FlapDLCSubsystem::OnManifestFetched(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bSucceeded)
{
    bManifestLoading = false;

    const bool bOk = bSucceeded && Response.IsValid() && Response->GetResponseCode() == 200;
    if (bOk)
    {
        ParseManifest(Response->GetContentAsString());
        bManifestLoaded = true;
        ManifestError.Empty();
        UE_LOG(LogTemp, Log, TEXT("DLC: manifest loaded (%d worlds)"), Manifest.Num());
    }
    else
    {
        if (Response.IsValid() && Response->GetResponseCode() > 0)
        {
            ManifestError = FString::Printf(TEXT("DLC server error (HTTP %d)"), Response->GetResponseCode());
        }
        else
        {
            ManifestError = TEXT("Cannot reach the DLC server");
        }
        UE_LOG(LogTemp, Error, TEXT("DLC: manifest fetch failed (code %d, succeeded=%d)"),
            Response.IsValid() ? Response->GetResponseCode() : -1,
            bSucceeded ? 1 : 0);
    }

    OnManifestLoaded.Broadcast(bOk);

    // Resume any requests that were queued while the manifest was loading.
    TArray<FName> Pending = PendingRequests;
    PendingRequests.Reset();
    for (const FName WorldName : Pending)
    {
        if (!bOk)
        {
            Downloading.Remove(WorldName);
            DownloadReceived.Remove(WorldName);
            DownloadTotal.Remove(WorldName);
            DownloadErrors.Add(WorldName, ManifestError.IsEmpty() ? TEXT("DLC catalog unavailable") : ManifestError);
            OnDownloadComplete.Broadcast(WorldName, false);
        }
        else
        {
            StartDownload(WorldName);
        }
    }
}

void UBorn2FlapDLCSubsystem::ParseManifest(const FString& JsonString)
{
    // Tolerate a UTF-8 BOM from the host.
    FString Clean = JsonString;
    if (Clean.StartsWith(TEXT("\xFEFF")))
    {
        Clean.RightChopInline(1);
    }

    TSharedPtr<FJsonObject> Root;
    TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Clean);
    if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
    {
        UE_LOG(LogTemp, Error, TEXT("DLC: failed to parse manifest JSON"));
        return;
    }

    const TArray<TSharedPtr<FJsonValue>>* Worlds = nullptr;
    if (!Root->TryGetArrayField(TEXT("worlds"), Worlds))
    {
        UE_LOG(LogTemp, Error, TEXT("DLC: manifest has no 'worlds' array"));
        return;
    }

    for (const TSharedPtr<FJsonValue>& Value : *Worlds)
    {
        const TSharedPtr<FJsonObject>* Obj = nullptr;
        if (!Value.IsValid() || !Value->TryGetObject(Obj) || !Obj->IsValid())
        {
            continue;
        }

        FWorldManifestEntry Entry;
        (*Obj)->TryGetStringField(TEXT("name"), Entry.Name);
        (*Obj)->TryGetNumberField(TEXT("chunk_id"), Entry.ChunkId);
        (*Obj)->TryGetStringField(TEXT("world_version"), Entry.WorldVersion);
        (*Obj)->TryGetStringField(TEXT("download_url"), Entry.DownloadURL);
        (*Obj)->TryGetNumberField(TEXT("size_bytes"), Entry.SizeBytes);
        (*Obj)->TryGetStringField(TEXT("sha1"), Entry.Sha1);

        if (Entry.Name.IsEmpty())
        {
            UE_LOG(LogTemp, Warning, TEXT("DLC: skipping manifest entry with no 'name'"));
            continue;
        }
        Manifest.Add(FName(*Entry.Name), Entry);
    }
}

void UBorn2FlapDLCSubsystem::StartDownload(FName WorldName)
{
    const FWorldManifestEntry* Entry = Manifest.Find(WorldName);
    if (!Entry)
    {
        DownloadErrors.Add(WorldName, TEXT("World not listed in the manifest"));
        UE_LOG(LogTemp, Error, TEXT("DLC: world '%s' is not listed in the manifest"), *WorldName.ToString());
        Downloading.Remove(WorldName);
        DownloadReceived.Remove(WorldName);
        DownloadTotal.Remove(WorldName);
        OnDownloadComplete.Broadcast(WorldName, false);
        return;
    }

    if (IsVersionCurrent(WorldName, *Entry))
    {
        // Already have the right version on disk; just ensure it is mounted.
        const FString PakPath = GetDLCFileName(WorldName);
        const bool bMounted = MountPakFile(PakPath);
        if (bMounted)
        {
            DownloadErrors.Remove(WorldName);
        }
        else
        {
            DownloadErrors.Add(WorldName, TEXT("Failed to mount the world pak"));
        }
        Downloading.Remove(WorldName);
        DownloadReceived.Remove(WorldName);
        DownloadTotal.Remove(WorldName);
        OnDownloadComplete.Broadcast(WorldName, bMounted);
        return;
    }

    FString URL = Entry->DownloadURL;
    if (URL.IsEmpty())
    {
        URL = GetBaseURL() + WorldName.ToString() + TEXT(".b2f-world");
    }

    DownloadErrors.Remove(WorldName);
    DownloadReceived.Add(WorldName, 0);
    DownloadTotal.Add(WorldName, Entry ? Entry->SizeBytes : 0);

    TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
    Request->SetURL(URL);
    Request->SetVerb(TEXT("GET"));
    Request->SetTimeout(1200.0f);
    // GitHub release assets 302-redirect to a signed storage URL. The curl
    // backend follows redirects by default (CURLOPT_FOLLOWLOCATION is always
    // set), so no explicit call is needed.
    Request->OnRequestProgress64().BindUObject(this, &UBorn2FlapDLCSubsystem::OnRequestProgress, WorldName);
    Request->OnProcessRequestComplete().BindUObject(this, &UBorn2FlapDLCSubsystem::OnDownloadFinished, WorldName);
    ActiveRequests.Add(WorldName, Request);
    Request->ProcessRequest();

    UE_LOG(LogTemp, Log, TEXT("DLC: downloading %s from %s"), *WorldName.ToString(), *URL);
}

void UBorn2FlapDLCSubsystem::OnRequestProgress(FHttpRequestPtr Request, uint64 BytesSent, uint64 BytesReceived, FName WorldName)
{
    DownloadReceived.Add(WorldName, (int64)BytesReceived);
}

void UBorn2FlapDLCSubsystem::OnDownloadFinished(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bSucceeded, FName WorldName)
{
    if (Cancelled.Contains(WorldName))
    {
        Cancelled.Remove(WorldName);
        ActiveRequests.Remove(WorldName);
        Downloading.Remove(WorldName);
        DownloadReceived.Remove(WorldName);
        DownloadTotal.Remove(WorldName);
        return; // already reported via CancelWorldDownload
    }

    bool bSuccess = false;
    FString ErrorReason;
    const FWorldManifestEntry* Entry = Manifest.Find(WorldName);

    if (bSucceeded && Response.IsValid() && Response->GetResponseCode() == 200)
    {
        const TArray<uint8>& Data = Response->GetContent();
        FString VerifyError;
        if (Data.Num() > 0 && VerifyDownload(Data, Entry, VerifyError))
        {
            const FString PakPath = GetDLCFileName(WorldName);
            // If an older version of this world's pak is already mounted, release
            // its file handle before overwriting the file — otherwise the write can
            // hit a sharing violation and the subsequent mount would fail.
            UnmountPakFile(PakPath);
            if (FFileHelper::SaveArrayToFile(Data, *PakPath))
            {
                if (MountPakFile(PakPath))
                {
                    if (Entry)
                    {
                        WriteVersionFile(WorldName, Entry->WorldVersion);
                    }
                    bSuccess = true;
                    UE_LOG(LogTemp, Log, TEXT("DLC: mounted %s"), *PakPath);
                }
                else
                {
                    ErrorReason = TEXT("Failed to mount the world pak");
                    UE_LOG(LogTemp, Error, TEXT("DLC: failed to mount %s"), *PakPath);
                }
            }
            else
            {
                ErrorReason = TEXT("Failed to save the downloaded file");
                UE_LOG(LogTemp, Error, TEXT("DLC: failed to write %s"), *PakPath);
            }
        }
        else
        {
            ErrorReason = FString::Printf(TEXT("Download verification failed (%s)"), *VerifyError);
            UE_LOG(LogTemp, Error, TEXT("DLC: download verification failed for %s: %s"), *WorldName.ToString(), *VerifyError);
        }
    }
    else
    {
        if (Response.IsValid() && Response->GetResponseCode() > 0)
        {
            ErrorReason = FString::Printf(TEXT("Download failed (HTTP %d)"), Response->GetResponseCode());
        }
        else
        {
            ErrorReason = TEXT("Download failed (connection error)");
        }
        UE_LOG(LogTemp, Error, TEXT("DLC: download failed for %s (code %d, succeeded=%d)"),
            *WorldName.ToString(),
            Response.IsValid() ? Response->GetResponseCode() : -1,
            bSucceeded ? 1 : 0);
    }

    if (bSuccess)
    {
        DownloadErrors.Remove(WorldName);
    }
    else if (!ErrorReason.IsEmpty())
    {
        DownloadErrors.Add(WorldName, ErrorReason);
    }

    ActiveRequests.Remove(WorldName);
    Downloading.Remove(WorldName);
    DownloadReceived.Remove(WorldName);
    DownloadTotal.Remove(WorldName);
    OnDownloadComplete.Broadcast(WorldName, bSuccess);
}

void UBorn2FlapDLCSubsystem::MountAllDownloadedChunks()
{
    for (const FWorldChunk& WC : WorldChunks)
    {
        const FString PakPath = GetDLCFileName(FName(WC.World));
        if (FPaths::FileExists(PakPath) && MountPakFile(PakPath))
        {
            UE_LOG(LogTemp, Log, TEXT("DLC: auto-mounted %s"), *PakPath);
        }
    }
}

FPakPlatformFile* UBorn2FlapDLCSubsystem::GetPakPlatformFile() const
{
    FPakPlatformFile* PakPlatformFile = static_cast<FPakPlatformFile*>(
        FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName()));
    if (PakPlatformFile)
    {
        return PakPlatformFile;
    }

    // Editor (-game) runs do not put the pak wrapper into the platform-file chain
    // (FPakPlatformFile::ShouldBeUsed() returns false without -UsePaks), so
    // FindPlatformFile() returns null and Mount() would never be reached — which
    // is why "failed to mount" had zero LogPakFile output. The PakFile module
    // singleton still exists; give it the physical platform file as its lower
    // level so runtime Mount/Unmount work there too. Packaged builds never hit
    // this branch (the wrapper is already in the chain).
    IPlatformFile* Singleton = FPlatformFileManager::Get().GetPlatformFile(FPakPlatformFile::GetTypeName());
    PakPlatformFile = static_cast<FPakPlatformFile*>(Singleton);
    if (PakPlatformFile && PakPlatformFile->GetLowerLevel() == nullptr)
    {
        PakPlatformFile->SetLowerLevel(&FPlatformFileManager::Get().GetPlatformFile());
    }
    return PakPlatformFile;
}

void UBorn2FlapDLCSubsystem::UnmountPakFile(const FString& PakPath) const
{
    FPakPlatformFile* PakPlatformFile = GetPakPlatformFile();
    if (!PakPlatformFile)
    {
        return;
    }
    PakPlatformFile->Unmount(*FPaths::ConvertRelativePathToFull(PakPath));
}

bool UBorn2FlapDLCSubsystem::MountPakFile(const FString& PakPath) const
{
    FPakPlatformFile* PakPlatformFile = GetPakPlatformFile();
    if (!PakPlatformFile)
    {
        return false;
    }

    // The downloaded .b2f-world is a legacy .pak with no companion .utoc/.ucas
    // IoStore container (the project cooks with bUseIoStore=False). UE 5.8's
    // Mount() returns false for such a pak unless we opt out of the container-file
    // step, because it otherwise leaves IoStoreSuccess "Unknown" (no .utoc found)
    // and the final gate is `bPakSuccess && IoStoreSuccess.IsOk()`.
    //
    // ALSO: Mount() resolves the filename against the process CWD via
    // LowerLevel->FileExists(). FPaths::ProjectSavedDir() can return a path that
    // is relative to the executable's base dir (e.g. "../../../../BORN 2 FLAP/...")
    // in -game launches, which does NOT resolve correctly against CWD — the mount
    // then fails silently (no LogPakFile warning at all). Normalize to absolute
    // first so the write (SaveArrayToFile) and the mount agree on the same file.
    const FString AbsolutePakPath = FPaths::ConvertRelativePathToFull(PakPath);

    // Idempotent: an already-mounted pak (e.g. the startup auto-mount) needs no
    // re-mount — mounting again would stack a duplicate PakFiles entry.
    TSet<FString> MountedPakFiles;
    PakPlatformFile->GetMountedPakFilenames(MountedPakFiles);
    if (MountedPakFiles.Contains(AbsolutePakPath))
    {
        return true;
    }

    // An update may leave a stale mount at this exact path; drop it before
    // mounting the freshly written pak.
    PakPlatformFile->Unmount(*AbsolutePakPath);

    FPakMountArgs MountArgs;
    MountArgs.PakFilename = *AbsolutePakPath;
    MountArgs.PakOrder = 0;
    MountArgs.Path = nullptr;
    MountArgs.MountOptions.MountFlags = FPakMountOptions::EMountFlags::SkipContainerFile;
    MountArgs.bLoadIndex = true;
    return PakPlatformFile->Mount(MountArgs);
}

void UBorn2FlapDLCSubsystem::CancelWorldDownload(FName WorldName)
{
    FHttpRequestPtr* Req = ActiveRequests.Find(WorldName);
    if (Req && (*Req).IsValid())
    {
        Cancelled.Add(WorldName);
        (*Req)->CancelRequest();
    }

    Downloading.Remove(WorldName);
    DownloadReceived.Remove(WorldName);
    DownloadTotal.Remove(WorldName);
    DownloadErrors.Remove(WorldName);
    OnDownloadComplete.Broadcast(WorldName, false);
}

bool UBorn2FlapDLCSubsystem::DeleteWorld(FName WorldName)
{
    // Only downloadable DLC worlds can be deleted to reclaim space; base-game
    // worlds ship in chunk 0 and cannot be removed at runtime.
    if (FindChunkId(WorldName) == 0)
    {
        return false;
    }
    // Never tear down a pak mid-download: the completion callback would then
    // write + re-mount into a deleted slot and report success.
    if (Downloading.Contains(WorldName))
    {
        return false;
    }

    const FString PakPath = GetDLCFileName(WorldName);
    // Release the mounted pak's file handle first — deleting a mounted pak from
    // underneath the platform file can fail (sharing violation) or leave a
    // dangling PakFiles entry that would shadow a later re-download.
    UnmountPakFile(PakPath);

    bool bDeleted = false;
    if (FPaths::FileExists(PakPath))
    {
        bDeleted = IFileManager::Get().Delete(*PakPath);
    }

    // Drop the version sidecar too so a future re-download is treated as a
    // fresh install (not "already current").
    const FString VersionPath = GetDLCVersionFile(WorldName);
    if (FPaths::FileExists(VersionPath))
    {
        IFileManager::Get().Delete(*VersionPath);
    }

    DownloadErrors.Remove(WorldName);
    DownloadReceived.Remove(WorldName);
    DownloadTotal.Remove(WorldName);
    return bDeleted;
}

int32 UBorn2FlapDLCSubsystem::FindChunkId(FName WorldName) const
{
    for (const FWorldChunk& WC : WorldChunks)
    {
        if (WorldName == FName(WC.World))
        {
            return WC.ChunkId;
        }
    }
    return 0; // unknown worlds are treated as base (no DLC)
}

FString UBorn2FlapDLCSubsystem::GetDLCFileName(FName WorldName) const
{
    return FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("DLC") / (WorldName.ToString() + TEXT(".b2f-world")));
}

FString UBorn2FlapDLCSubsystem::GetDLCVersionFile(FName WorldName) const
{
    return FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("DLC") / (WorldName.ToString() + TEXT(".b2f-world.version")));
}

FString UBorn2FlapDLCSubsystem::GetManifestURL() const
{
    FString URL;
    GConfig->GetString(TEXT("Born2FlapDLC"), TEXT("ManifestURL"), URL, GGameIni);
    if (URL.IsEmpty())
    {
        URL = TEXT("https://github.com/dantiel/BORN-2-FLAP/releases/download/dlc/DLCManifest.json");
    }
    return URL;
}

FString UBorn2FlapDLCSubsystem::GetBaseURL() const
{
    FString BaseURL;
    GConfig->GetString(TEXT("Born2FlapDLC"), TEXT("BaseURL"), BaseURL, GGameIni);
    if (BaseURL.IsEmpty())
    {
        BaseURL = TEXT("https://github.com/dantiel/BORN-2-FLAP/releases/download/dlc/");
    }
    if (!BaseURL.EndsWith(TEXT("/")))
    {
        BaseURL += TEXT("/");
    }
    return BaseURL;
}

bool UBorn2FlapDLCSubsystem::IsVersionCurrent(FName WorldName, const FWorldManifestEntry& Entry) const
{
    const FString PakPath = GetDLCFileName(WorldName);
    if (!FPaths::FileExists(PakPath))
    {
        return false;
    }
    if (Entry.WorldVersion.IsEmpty())
    {
        return true; // no version to compare against; the file is enough
    }

    FString LocalVersion;
    if (!FFileHelper::LoadFileToString(LocalVersion, *GetDLCVersionFile(WorldName)))
    {
        return false;
    }
    return LocalVersion.TrimStartAndEnd() == Entry.WorldVersion;
}

void UBorn2FlapDLCSubsystem::WriteVersionFile(FName WorldName, const FString& Version) const
{
    FFileHelper::SaveStringToFile(Version, *GetDLCVersionFile(WorldName));
}

bool UBorn2FlapDLCSubsystem::VerifyDownload(const TArray<uint8>& Data, const FWorldManifestEntry* Entry, FString& OutError) const
{
    if (!Entry)
    {
        return true; // no manifest metadata to check against
    }
    if (Entry->SizeBytes > 0 && Data.Num() != Entry->SizeBytes)
    {
        OutError = FString::Printf(TEXT("size mismatch (got %d, expected %lld)"), Data.Num(), (long long)Entry->SizeBytes);
        return false;
    }
    if (!Entry->Sha1.IsEmpty())
    {
        const FSHAHash Actual = FSHA1::HashBuffer(Data.GetData(), Data.Num());
        const FString ActualHex = Actual.ToString().ToLower();
        if (ActualHex != Entry->Sha1.ToLower())
        {
            OutError = FString::Printf(TEXT("sha1 mismatch (got %s, expected %s)"), *ActualHex, *Entry->Sha1);
            return false;
        }
    }
    return true;
}