#include "ImageryDownloader.h"
#include "Async/Async.h"

#include "Pipeline/BlockParams.h"
#include "Components/SceneComponent.h"
#include "Misc/Paths.h"
#include "Blocks/PlanTiles.h"
#include "Blocks/DownloadTiles.h"
#include "Blocks/OpenTiles.h"
#include "Blocks/BuildMosaic.h"
#include "Blocks/CropRaster.h"
#include "Blocks/EncodeImagePNG.h"

DEFINE_LOG_CATEGORY_STATIC(LogImageryDownloader, Log, All);

AImageryDownloader::AImageryDownloader()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void AImageryDownloader::DownloadImage()
{
	check(IsInGameThread());
	if (bIsRunning) return;
	const FGeoBounds Bounds = AreaInput == EImageryAreaInput::Area
		? FGeoArea{CoordinateReferenceSystem, Center.X, Center.Y, HalfExtent.X, HalfExtent.Y}.ToBounds()
		: FGeoBounds{CoordinateReferenceSystem, Minimum.X, Minimum.Y, Maximum.X, Maximum.Y};
	if (!Bounds.IsValid() || TileUrlTemplate.IsEmpty() || OutputFilePath.IsEmpty()
		|| MaxConcurrentRequests <= 0
		|| MaxRetries < 0 || !FMath::IsFinite(TimeoutSeconds) || TimeoutSeconds <= 0 || MaxDownloadedMiB <= 0)
	{
		Status = TEXT("Invalid settings: check bounds, CRS, URL, output path and download limits.");
		UE_LOG(LogImageryDownloader, Error, TEXT("%s"), *Status);
		return;
	}
	const FString FilePath = FPaths::IsRelative(OutputFilePath)
		? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / OutputFilePath)
		: OutputFilePath;
	const FDownloadParams DownloadSettings{
		.MaxConcurrentRequests = MaxConcurrentRequests, .MaxRetries = MaxRetries,
		.TimeoutSeconds = TimeoutSeconds, .MaxResidentBytes = static_cast<int64>(MaxDownloadedMiB) * 1024 * 1024
	};
	const FTileParams TileSettings{.ServiceUrl = TileUrlTemplate, .Level = ZoomLevel, .Bounds = Bounds};
	const FImagePNGParams PNGSettings{.FilePath = FilePath};

	bIsRunning = true;
	Progress = 0.0;
	Status = TEXT("Downloading imagery");
	Resolution = FIntPoint{};
	SavedFilePath.Empty();
	const TWeakObjectPtr<AImageryDownloader> WeakThis(this);
	const FTerrainProgressCallback OnProgress = FTerrainProgressCallback::CreateLambda(
		[WeakThis](const double Fraction, const FString& Message)
	{
		if (AImageryDownloader* Actor = WeakThis.Get(); Actor && Actor->bIsRunning && !Actor->IsActorBeingDestroyed())
		{
			Actor->Progress = Fraction;
			Actor->Status = Message;
		}
	});
	ActiveCancellation.Emplace();
	const FCancellationToken Cancellation = ActiveCancellation->GetToken();
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, Bounds, Cancellation, TileSettings, DownloadSettings, PNGSettings, OnProgress]
	{
		auto Context = [&](const int32 Index)
		{
			return FBlockContext{.Cancellation = Cancellation, .Progress = FStageProgressReporter(OnProgress, Index, 6)};
		};
		// These blocks run on this worker. Only the download returns a future to wait for.
		auto PrepareImage = [&]() -> TImagePipelineResult<FImageryResult>
		{
			using FResult = TImagePipelineResult<FImageryResult>;
			if (Cancellation.IsCancellationRequested()) return FResult::Cancelled();
			auto Planned = FPlanTiles{TileSettings}.Execute(Context(0));
			if (Planned.GetStatus() == EImagePipelineResultStatus::Failure) return FResult::Failure(Planned.GetError());
			if (Planned.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested())
				return FResult::Cancelled();

			auto DownloadFuture = FDownloadTiles(DownloadSettings).Execute(Planned.TakeOutput(), Context(1));
			if (!DownloadFuture.IsValid()) 
				return FResult::Failure({
					.Code = TEXT("InvalidFuture"), .Message = TEXT("Download block returned an invalid future.")
				});
			auto Downloaded = DownloadFuture.Consume();
			if (Downloaded.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Downloaded.GetError());
			if (Downloaded.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

			auto Opened = FOpenTiles{{.PixelLayout = ETilePixelLayout::ImagePixels}}.Execute(Downloaded.TakeOutput(), Context(2));
			if (Opened.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Opened.GetError());
			if (Opened.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

			auto Tiles = Opened.TakeOutput();
			auto Mosaicked = FBuildMosaic{{.NoDataPolicy = EMosaicNoDataPolicy::PreserveSource}}.Execute(Tiles, Context(3));
			if (Mosaicked.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Mosaicked.GetError());
			if (Mosaicked.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

			auto Mosaic = Mosaicked.TakeOutput();
			auto Cropped = FCropRaster({.Bounds = Bounds}).Execute(Mosaic, Context(4));
			Mosaic = FMosaicDataset{};
			if (Cropped.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Cropped.GetError());
			if (Cropped.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

			auto Raster = Cropped.TakeOutput();
			auto Encoded = FEncodeImagePNG{PNGSettings}.Execute(Raster, Context(5));
			if (Encoded.GetStatus() == EImagePipelineResultStatus::Failure) 
				return Encoded;
			if (Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();
			return Encoded;
		};
		auto ImageResult = PrepareImage();
		// Publish the result during a normal editor game-thread tick.
		Async(EAsyncExecution::TaskGraphMainTick,
			[WeakThis, ImageResult = MoveTemp(ImageResult)]() mutable
		{
			check(IsInGameThread());
			AImageryDownloader* Actor = WeakThis.Get();
			if (!Actor || Actor->IsActorBeingDestroyed()) return;
			auto Result = MoveTemp(ImageResult);
			Actor->ActiveCancellation.Reset();
			Actor->bIsRunning = false;
			if (Result.GetStatus() == EImagePipelineResultStatus::Success)
			{
                const auto Output = Result.TakeOutput();
                Actor->Resolution = Output.Resolution;
                Actor->SavedFilePath = Output.FilePath;
                Actor->Progress = 1.0;
                Actor->Status = FString::Printf(TEXT("Saved image: %d x %d pixels to %s"), Output.Resolution.X, Output.Resolution.Y, *Output.FilePath);
                UE_LOG(LogImageryDownloader, Log, TEXT("%s"), *Actor->Status);
			}
			else if (Result.GetStatus() == EImagePipelineResultStatus::Failure)
			{
				Actor->Status = FString::Printf(TEXT("%s: %s"), *Result.GetError().Code.ToString(), *Result.GetError().Message);
				UE_LOG(LogImageryDownloader, Error, TEXT("%s"), *Actor->Status);
			}
			else Actor->Status = TEXT("Cancelled");
		});
	});
}

void AImageryDownloader::CancelDownload()
{
	if (!ActiveCancellation.IsSet()) return;
	ActiveCancellation->Cancel();
	Status = TEXT("Cancelling image download");
}

void AImageryDownloader::Destroyed()
{
	CancelDownload();
	Super::Destroyed();
}

void AImageryDownloader::BeginDestroy()
{
	if (ActiveCancellation.IsSet()) ActiveCancellation->Cancel();
	Super::BeginDestroy();
}

