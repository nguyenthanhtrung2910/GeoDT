#include "Blocks/DownloadTiles.h"
#include "Pipeline/ImagePipeline.h"
#include "Pipeline/BlockIOs.h"
#include "Pipeline/BlockParams.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Pipeline/ImagePipelineResult.h"
#include "Pipeline/BlockContext.h"


// Serialize mutable download state on the HTTP thread, independently of the game thread.
// HTTP transfers are asynchronous; Execute waits on the calling thread.
class FTileDownloads : public TSharedFromThis<FTileDownloads, ESPMode::ThreadSafe>
{
public:
    using FResult = TImagePipelineResult<void>;
    explicit FTileDownloads(TArray<FTile>& InTiles) : Tiles(InTiles) {}
    TArray<FTile>& Tiles;
    FDownloadParams Settings;
    FBlockContext Context;
    TPromise<FResult> Promise;

    void Start()
    {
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
        Settings.ServiceUrl.TrimStartAndEndInline();
        if (!(Settings.ServiceUrl.StartsWith(TEXT("https://")) || Settings.ServiceUrl.StartsWith(TEXT("http://"))))
        {
            Promise.SetValue(FResult::Failure({.Code = TEXT("InvalidDownloadTile"), .Message = TEXT("A HTTP(S) tile URL template is required.")}));
            return;
        }
        for (const FTile& Tile : Tiles)
        {
            if (!Tile.DownloadedBytes.IsEmpty() || Tile.Raster.GetDataset())
            {
                Promise.SetValue(FResult::Failure({.Code = TEXT("InvalidDownloadTile"), .Message = TEXT("Downloading requires tiles with empty bytes and no dataset.")}));
                return;
            }
        }
        Attempts.Init(0, Tiles.Num());
        ScheduleCancellationCheck();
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
    FImagePipelineError Error;

    void ScheduleCancellationCheck()
    {
        TWeakPtr<FTileDownloads, ESPMode::ThreadSafe> Weak = AsShared();
        FHttpModule::Get().GetHttpManager().AddHttpThreadTask([Weak]
        {
            const auto Self = Weak.Pin();
            if (!Self || Self->Finished) return;
            if (Self->Context.Cancellation.IsCancellationRequested()) Self->Stop(true, {});
            if (!Self->Finished) Self->ScheduleCancellationCheck();
        }, 0.1f);
    }

    void FinishIfReady()
    {
        if (Finished || Active.Num() != 0 || (!Stopping && Completed != Tiles.Num())) return;
        Finished = true;
        if (Stopping)
        {
            Promise.SetValue(Cancelled ? FResult::Cancelled() : FResult::Failure(MoveTemp(Error)));
        }
        else
        {
            Context.Progress.Report(1.0, TEXT("Downloaded terrain tiles"));
            Promise.SetValue(FResult::Success());
        }
    }

    void Stop(const bool bCancelled, FImagePipelineError InError)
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
        const FElevationTileId& Id = Tiles[Index].Id;
        const FString Url = Settings.ServiceUrl
            .Replace(TEXT("{z}"), *FString::FromInt(Id.Level), ESearchCase::CaseSensitive)
            .Replace(TEXT("{x}"), *FString::FromInt(Id.Column), ESearchCase::CaseSensitive)
            .Replace(TEXT("{y}"), *FString::FromInt(Id.Row), ESearchCase::CaseSensitive);
        Request->SetURL(Url);
        Request->SetVerb(TEXT("GET"));
        Request->SetTimeout(static_cast<float>(Settings.TimeoutSeconds));
        Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
        ++Attempts[Index];
        Request->OnProcessRequestComplete().BindLambda(
            [Self = AsShared(), Index](const FHttpRequestPtr& CompletedRequest, const FHttpResponsePtr& Response,
                                       const bool bSuccess)
            {
                // Some backends complete on other threads. Marshal all state changes
                // to the HTTP thread, including callbacks invoked inline during startup.
                FHttpModule::Get().GetHttpManager().AddHttpThreadTask(
                    [Self, Index, CompletedRequest, Response, bSuccess]
                    {
                        Self->Complete(Index, CompletedRequest, Response, bSuccess);
                    });
            });
        // Some HTTP implementations call completion inline when starting fails.
        if (!Request->ProcessRequest()) Complete(Index, Request, nullptr, false);
    }

    void Complete(const int32 Index, const FHttpRequestPtr& Request, const FHttpResponsePtr& Response, const bool bSuccess)
    {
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

FDownloadTiles::FDownloadTiles(FImagePipeline& InPipeline, FDownloadParams InSettings)
    : IImagePipelineBlock{InPipeline}, Settings{MoveTemp(InSettings)} {}

TImagePipelineResult<void> FDownloadTiles::Execute(const FBlockContext& Context) const
{
    auto Downloads = MakeShared<FTileDownloads, ESPMode::ThreadSafe>(Pipeline.Tiles);
    Downloads->Settings = Settings;
    Downloads->Context = Context;
    auto Future = Downloads->Promise.GetFuture();
    // The job borrows caller-owned tiles and owns its settings/context until completion.
    FHttpModule::Get().GetHttpManager().AddHttpThreadTask([Downloads] { Downloads->Start(); });
    return Future.Consume();
}
