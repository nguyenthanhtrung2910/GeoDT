#include "TerrainDownloadActor.h"
#include "Async/Async.h"

#include "Pipeline/BlockParams.h"
#include "Components/SceneComponent.h"
#include "Misc/Paths.h"
#include "Blocks/PlanTiles.h"
#include "Blocks/DownloadTiles.h"
#include "Blocks/OpenTiles.h"
#include "Blocks/GeoreferenceTiles.h"
#include "Blocks/BuildMosaic.h"
#include "Blocks/CropRaster.h"
#include "Blocks/EncodeHeightmapPNG.h"
#include "SpawnLandscape.h"

DEFINE_LOG_CATEGORY_STATIC(LogTerrainDownloadActor, Log, All);

ATerrainDownloadActor::ATerrainDownloadActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void ATerrainDownloadActor::SpawnLandscape()
{
	check(IsInGameThread());
	if (bIsRunning) return;
	const FGeoBounds Bounds = AreaInput == ETerrainAreaInput::Area
		? FGeoArea{
			.CoordinateReferenceSystem = CoordinateReferenceSystem, .CenterX = Center.X, .CenterY = Center.Y,
			.HalfExtentX = HalfExtent.X, .HalfExtentY = HalfExtent.Y
		}.ToBounds()
		: FGeoBounds{
			.CoordinateReferenceSystem = CoordinateReferenceSystem, .MinX = Minimum.X, .MinY = Minimum.Y,
			.MaxX = Maximum.X, .MaxY = Maximum.Y
		};
	if (!Bounds.IsValid() || TileUrlTemplate.IsEmpty() || (bSavePNGToFile && OutputFilePath.IsEmpty())
		|| MaxConcurrentRequests <= 0
		|| MaxRetries < 0 || !FMath::IsFinite(TimeoutSeconds) || TimeoutSeconds <= 0 || MaxDownloadedMiB <= 0)
	{
		Status = TEXT("Invalid settings: check bounds, CRS, URL, output path and download limits.");
		UE_LOG(LogTerrainDownloadActor, Error, TEXT("%s"), *Status);
		return;
	}
	const FString FilePath = FPaths::IsRelative(OutputFilePath)
		? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / OutputFilePath)
		: OutputFilePath;
	const FDownloadParams DownloadSettings{
		.ServiceUrl = TileUrlTemplate,
		.MaxConcurrentRequests = MaxConcurrentRequests, .MaxRetries = MaxRetries,
		.TimeoutSeconds = TimeoutSeconds, .MaxResidentBytes = static_cast<int64>(MaxDownloadedMiB) * 1024 * 1024
	};
	const FTileParams TileSettings{.Level = ZoomLevel, .Bounds = Bounds};
	const FPNGParams PNGSettings{.bSaveToFile = bSavePNGToFile, .FilePath = FilePath};

	bIsRunning = true;
	Progress = 0.0;
	Status = TEXT("Preparing terrain for Landscape");
	MinElevationMeters = MaxElevationMeters = 0.0;
	const bool bTrimPadding = bTrimLandscapePadding;
	const TWeakObjectPtr<ATerrainDownloadActor> WeakThis(this);
	const FTerrainProgressCallback OnProgress = FTerrainProgressCallback::CreateLambda(
		[WeakThis](const double Fraction, const FString& Message)
	{
		if (ATerrainDownloadActor* Actor = WeakThis.Get(); Actor && Actor->bIsRunning && !Actor->IsActorBeingDestroyed())
		{
			Actor->Progress = Fraction;
			Actor->Status = Message;
		}
	});
	ActiveCancellation.Emplace();
	const FCancellationToken Cancellation = ActiveCancellation->GetToken();
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, Bounds, Cancellation, TileSettings, DownloadSettings, PNGSettings, bTrimPadding, OnProgress]
	{
		auto Context = [&](const int32 Index)
		{
			return FBlockContext{.Cancellation = Cancellation, .Progress = FStageProgressReporter(OnProgress, Index, 8)};
		};
		// These blocks run on this worker. Only the download returns a future to wait for.
		auto PrepareHeightmap = [&]() -> TImagePipelineResult<FHeightMapResult>
		{
			using FResult = TImagePipelineResult<FHeightMapResult>;
			if (Cancellation.IsCancellationRequested()) return FResult::Cancelled();
			auto Planned = FPlanTiles{TileSettings}.Execute(Context(0));
			if (Planned.GetStatus() == EImagePipelineResultStatus::Failure) return FResult::Failure(Planned.GetError());
			if (Planned.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested())
				return FResult::Cancelled();

			auto Tiles = Planned.TakeOutput();
			auto DownloadFuture = FDownloadTiles(DownloadSettings).Execute(Tiles, Context(1));
			if (!DownloadFuture.IsValid()) 
				return FResult::Failure({
					.Code = TEXT("InvalidFuture"), .Message = TEXT("Download block returned an invalid future.")
				});
			auto Downloaded = DownloadFuture.Consume();
			if (Downloaded.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Downloaded.GetError());
			if (Downloaded.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

			auto Opened = FOpenTiles{}.Execute(Tiles, Context(2));
			if (Opened.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Opened.GetError());
			if (Opened.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

            auto Georeferenced = FGeoreferenceTiles{{}}.Execute(Tiles, Context(3));
            if (Georeferenced.GetStatus() == EImagePipelineResultStatus::Failure) return FResult::Failure(Georeferenced.GetError());
            if (Georeferenced.GetStatus() == EImagePipelineResultStatus::Cancelled) return FResult::Cancelled();
			auto Mosaicked = FBuildMosaic{}.Execute(Tiles, Context(4));
			if (Mosaicked.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Mosaicked.GetError());
			if (Mosaicked.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

			auto Mosaic = Mosaicked.TakeOutput();
			auto Cropped = FCropRaster({.Bounds = Bounds}).Execute(Mosaic, Context(5));
			Mosaic = FRasterDataset{};
			if (Cropped.GetStatus() == EImagePipelineResultStatus::Failure) 
				return FResult::Failure(Cropped.GetError());
			if (Cropped.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();

			auto Raster = Cropped.TakeOutput();
			auto Encoded = FEncodeHeightmapPNG(PNGSettings).Execute(Raster, Context(6));
			if (Encoded.GetStatus() == EImagePipelineResultStatus::Failure) 
				return Encoded;
			if (Cancellation.IsCancellationRequested()) 
				return FResult::Cancelled();
			return Encoded;
		};
		auto HeightmapResult = PrepareHeightmap();
		// Run during a normal game-thread tick so renderer tasks inherit the current frame's
		// FAppTime, rather than the thread-pool worker's missing inherited context.
		Async(EAsyncExecution::TaskGraphMainTick,
			[WeakThis, Cancellation, bTrimPadding, OnProgress, HeightmapResult = MoveTemp(HeightmapResult)]() mutable
		{
			check(IsInGameThread());
			ATerrainDownloadActor* Actor = WeakThis.Get();
			if (!Actor || Actor->IsActorBeingDestroyed()) return;
			auto Spawn = [&]() -> TImagePipelineResult<FSpawnLandscapeResult>
			{
				using FResult = TImagePipelineResult<FSpawnLandscapeResult>;
				if (HeightmapResult.GetStatus() == EImagePipelineResultStatus::Failure) 
					return FResult::Failure(HeightmapResult.GetError());
				if (HeightmapResult.GetStatus() == EImagePipelineResultStatus::Cancelled || Cancellation.IsCancellationRequested()) 
					return FResult::Cancelled();
				return FSpawnLandscape(Actor->GetWorld(), true, bTrimPadding).Execute(HeightmapResult.TakeOutput(),
					{.Cancellation = Cancellation, .Progress = FStageProgressReporter(OnProgress, 7, 8)});
			};
			auto Result = Spawn();
			Actor->ActiveCancellation.Reset();
			Actor->bIsRunning = false;
			if (Result.GetStatus() == EImagePipelineResultStatus::Success)
			{
				auto [Landscape, Resolution, MinElevation, MaxElevation] = Result.TakeOutput();
				Actor->SpawnedLandscape = Landscape;
				Actor->MinElevationMeters = MinElevation;
				Actor->MaxElevationMeters = MaxElevation;
				Actor->Progress = 1.0;
				Actor->Status = FString::Printf(TEXT("Created Landscape: %d x %d samples"), Resolution.X, Resolution.Y);
				UE_LOG(LogTerrainDownloadActor, Log, TEXT("%s"), *Actor->Status);
			}
			else if (Result.GetStatus() == EImagePipelineResultStatus::Failure)
			{
				Actor->Status = FString::Printf(TEXT("%s: %s"), *Result.GetError().Code.ToString(), *Result.GetError().Message);
				UE_LOG(LogTerrainDownloadActor, Error, TEXT("%s"), *Actor->Status);
			}
			else Actor->Status = TEXT("Cancelled");
		});
	});
}

void ATerrainDownloadActor::CancelDownload()
{
	if (!ActiveCancellation.IsSet()) return;
	ActiveCancellation->Cancel();
	Status = TEXT("Cancelling terrain creation");
}

void ATerrainDownloadActor::Destroyed()
{
	CancelDownload();
	Super::Destroyed();
}

void ATerrainDownloadActor::BeginDestroy()
{
	if (ActiveCancellation.IsSet()) ActiveCancellation->Cancel();
	Super::BeginDestroy();
}
