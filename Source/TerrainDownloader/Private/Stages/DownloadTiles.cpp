#include "Stages/DownloadTiles.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

namespace
{
using FResult = TTerrainResult<TArray<FTile>>;

// All mutable state and completion delegates are confined to the game thread.
// HTTP transfers themselves are asynchronous; no thread waits for network I/O.
class FTileDownloads : public TSharedFromThis<FTileDownloads>
{
public:
    TArray<FTile> Tiles;
    FDownloadSettings Settings;
    FStageContext Context;
    TPromise<FResult> Promise;

    void Start()
    {
        check(IsInGameThread());
        if (Context.Cancellation.IsCancellationRequested())
        {
            Promise.SetValue(FResult::Cancelled());
            return;
        }
        if (Settings.MaxConcurrentRequests <= 0 || Settings.MaxRetries < 0
            || !FMath::IsFinite(Settings.TimeoutSeconds) || Settings.TimeoutSeconds <= 0
            || Settings.TimeoutSeconds > MAX_flt || Settings.MaxResidentBytes <= 0)
        {
            Promise.SetValue(FResult::Failure({
                .Code = TEXT("InvalidDownloadSettings"),
                .Message = TEXT("Download limits and timeout must be positive; retries must be nonnegative.")
            }));
            return;
        }
        for (FTile& Tile : Tiles)
        {
            if (!(Tile.Url.StartsWith(TEXT("https://")) || Tile.Url.StartsWith(TEXT("http://")))
                || Tile.Dataset != nullptr)
            {
                Promise.SetValue(FResult::Failure({
                    .Code = TEXT("InvalidDownloadTile"),
                    .Message = TEXT("Tiles require HTTP(S) URLs and no existing dataset before downloading.")
                }));
                return;
            }
        }
        for (FTile& Tile : Tiles) Tile.DownloadedBytes.Empty();
        Attempts.Init(0, Tiles.Num());
        TWeakPtr<FTileDownloads> Weak = AsShared();
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
        {
            const auto Self = Weak.Pin();
            if (!Self || Self->Finished) return false;
            if (Self->Context.Cancellation.IsCancellationRequested()) Self->Stop(true, {});
            return !Self->Finished;
        }), 0.1f);
        Pump();
    }

private:
    TMap<int32, FHttpRequestPtr> Active;
    TArray<int32> Attempts;
    int32 Next = 0;
    int32 Completed = 0;
    int64 ResidentBytes = 0;
    bool Stopping = false;
    bool Cancelled = false;
    bool Finished = false;
    FTerrainError Error;

    void FinishIfReady()
    {
        if (Finished || Active.Num() != 0 || (!Stopping && Completed != Tiles.Num())) return;
        Finished = true;
        if (Stopping)
        {
            Tiles.Empty();
            Promise.SetValue(Cancelled ? FResult::Cancelled() : FResult::Failure(MoveTemp(Error)));
        }
        else
        {
            Context.Progress.Report(1.0, TEXT("Downloaded terrain tiles"));
            Promise.SetValue(FResult::Success(MoveTemp(Tiles)));
        }
    }

    void Stop(const bool bCancelled, FTerrainError InError)
    {
        if (Stopping || Finished) return;
        Stopping = true;
        Cancelled = bCancelled;
        Error = MoveTemp(InError);
        // Snapshot because CancelRequest may invoke completion immediately.
        TArray<FHttpRequestPtr> Requests;
        Active.GenerateValueArray(Requests);
        for (const auto& Request : Requests) Request->CancelRequest();
        FinishIfReady();
    }

    void Pump()
    {
        if (Context.Cancellation.IsCancellationRequested()) Stop(true, {});
        while (!Stopping && Active.Num() < Settings.MaxConcurrentRequests && Next < Tiles.Num())
            Begin(Next++);
        FinishIfReady();
    }

    void Begin(int32 Index)
    {
        const auto Request = FHttpModule::Get().CreateRequest();
        Active.Add(Index, Request);
        Request->SetURL(Tiles[Index].Url);
        Request->SetVerb(TEXT("GET"));
        Request->SetTimeout(static_cast<float>(Settings.TimeoutSeconds));
        Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
        ++Attempts[Index];
        Request->OnProcessRequestComplete().BindLambda(
            [Self = AsShared(), Index](const FHttpRequestPtr& CompletedRequest, const FHttpResponsePtr& Response,
                                       const bool bSuccess)
            {
                Self->Complete(Index, CompletedRequest, Response, bSuccess);
            });
        // Some HTTP implementations call completion inline when starting fails.
        if (!Request->ProcessRequest()) Complete(Index, Request, nullptr, false);
    }

    void Complete(const int32 Index, const FHttpRequestPtr& Request, const FHttpResponsePtr& Response, const bool bSuccess)
    {
        check(IsInGameThread());
        if (const auto* Current = Active.Find(Index); !Current || *Current != Request) return;
        Active.Remove(Index);
        if (!Stopping && Context.Cancellation.IsCancellationRequested()) Stop(true, {});
        if (Stopping)
        {
            FinishIfReady();
            return;
        }
        if (const int32 Status = Response ? Response->GetResponseCode() : 0; !bSuccess || !Response || Status < 200 ||
            Status >= 300 || Response->GetContent().IsEmpty())
        {
            if (const bool Retryable = !bSuccess || !Response || Status == 408 || Status == 429 || Status >= 500;
                Retryable && Attempts[Index] <= Settings.MaxRetries)
            {
                Begin(Index);
                return;
            }
            Stop(false, {.Code = TEXT("TileDownloadFailed"), .Message = FString::Printf(
                TEXT("Tile %d failed after %d attempt(s), HTTP %d."), Index, Attempts[Index], Status)});
            return;
        }
        const TArray<uint8>& Bytes = Response->GetContent();
        // Caps retained tile payloads. HTTP response buffers use additional transient memory.
        if (Bytes.Num() > Settings.MaxResidentBytes - ResidentBytes)
        {
            Stop(false, {
                     .Code = TEXT("DownloadMemoryLimit"),
                     .Message = TEXT("Downloaded tile payloads exceed MaxResidentBytes.")
                 });
            return;
        }
        Tiles[Index].DownloadedBytes = Bytes;
        ResidentBytes += Bytes.Num();
        ++Completed;
        Context.Progress.Report(static_cast<double>(Completed) / Tiles.Num(), TEXT("Downloading terrain tiles"));
        Pump();
    }
};
}

FDownloadTiles::FDownloadTiles(FDownloadSettings InSettings) : Settings(MoveTemp(InSettings)) {}

TFuture<TTerrainResult<FDownloadTiles::FOutput>> FDownloadTiles::Execute(FInput Input, const FStageContext& Context) const
{
    auto Downloads = MakeShared<FTileDownloads>();
    Downloads->Tiles = MoveTemp(Input);
    Downloads->Settings = Settings;
    Downloads->Context = Context;
    auto Future = Downloads->Promise.GetFuture();
    // Own the tiles and context independently of this stage's lifetime.
    AsyncTask(ENamedThreads::GameThread, [Downloads] { Downloads->Start(); });
    return Future;
}
