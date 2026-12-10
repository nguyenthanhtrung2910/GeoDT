#include "TerrainDownloadActor.h"

#include "BlockParams.h"
#include "Components/SceneComponent.h"
#include "Misc/Paths.h"
#include "Pipeline/ImagePipeline.h"
#include "Blocks/BuildMosaic.h"
#include "Blocks/CropRaster.h"
#include "Blocks/DownloadTiles.h"
#include "Blocks/EncodePNG.h"
#include "Blocks/OpenTiles.h"
#include "Blocks/PlanTiles.h"
#include "Blocks/SpawnLandscape.h"

DEFINE_LOG_CATEGORY_STATIC(LogTerrainDownloadActor, Log, All);

ATerrainDownloadActor::ATerrainDownloadActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void ATerrainDownloadActor::DownloadPNG()
{
	if (bIsRunning) return;
	const FGeoBounds Bounds = AreaInput == ETerrainAreaInput::Area
		? FGeoArea{CoordinateReferenceSystem, Center.X, Center.Y, HalfExtent.X, HalfExtent.Y}.ToBounds()
		: FGeoBounds{CoordinateReferenceSystem, Minimum.X, Minimum.Y, Maximum.X, Maximum.Y};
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
		.MaxConcurrentRequests = MaxConcurrentRequests, .MaxRetries = MaxRetries,
		.TimeoutSeconds = TimeoutSeconds, .MaxResidentBytes = static_cast<int64>(MaxDownloadedMiB) * 1024 * 1024
	};
	auto Pipeline = MakeTerrainPipeline<FGeoBounds>()
		.Then(FPlanTiles({.ServiceUrl = TileUrlTemplate, .Level = ZoomLevel}))
		.Then(FDownloadTiles(DownloadSettings), EStageExecutor::GameThread)
		.Then(FOpenTiles())
		.Then(FBuildMosaic())
		.Then(FCropRaster({.Bounds = Bounds}))
		.Then(FEncodePNG({.bSaveToFile = bSavePNGToFile, .FilePath = FilePath}));

	bIsRunning = true;
	CachedHeightmap.Reset();
	bHasCachedHeightmap = false;
	Progress = 0.0;
	Status = TEXT("Starting terrain pipeline");
	MinElevationMeters = MaxElevationMeters = 0.0;
	const TWeakObjectPtr<ATerrainDownloadActor> WeakThis(this);
	FTerrainExecutionOptions Options;
	// The pipeline dispatches progress delegates on the game thread.
	Options.OnProgress = FTerrainProgressCallback::CreateLambda([WeakThis](double Fraction, const FString& Message)
	{
		if (ATerrainDownloadActor* Actor = WeakThis.Get(); Actor && Actor->bIsRunning)
		{
			Actor->Progress = Fraction;
			Actor->Status = Message;
		}
	});
	ActiveRun.Emplace(MoveTemp(Pipeline).Start(Bounds, MoveTemp(Options)));
	ActiveRun->TakeCompletion().Next([WeakThis](TImagePipelineResult<FPNGResult> Result) mutable
	{
		// Completion may originate on a worker; UObject properties are updated only here.
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Result = MoveTemp(Result)]() mutable
		{
			ATerrainDownloadActor* Actor = WeakThis.Get();
			if (!Actor) return;
			Actor->ActiveRun.Reset();
			Actor->bIsRunning = false;
			if (Result.GetStatus() == EImagePipelineResultStatus::Success)
			{
				Actor->CacheHeightmap(Result.TakeOutput());
				UE_LOG(LogTerrainDownloadActor, Log, TEXT("%s"), *Actor->Status);
			}
			else if (Result.GetStatus() == EImagePipelineResultStatus::Failure)
			{
				const FImagePipelineError& Error = Result.GetError();
				Actor->Status = FString::Printf(TEXT("%s: %s"), *Error.Code.ToString(), *Error.Message);
				UE_LOG(LogTerrainDownloadActor, Error, TEXT("%s"), *Actor->Status);
			}
			else Actor->Status = TEXT("Cancelled");
		});
	});
}

void ATerrainDownloadActor::CacheHeightmap(FPNGResult Heightmap)
{
	check(IsInGameThread());
	MinElevationMeters = Heightmap.Encoding.MinElevationMeters;
	MaxElevationMeters = Heightmap.Encoding.MaxElevationMeters;
	CachedHeightmap.Emplace(MoveTemp(Heightmap));
	bHasCachedHeightmap = true;
	Progress = 1.0;
	Status = TEXT("Heightmap cached. Ready to spawn Landscape.");
}

void ATerrainDownloadActor::SpawnLandscape()
{
	check(IsInGameThread());
	if (bIsRunning) return;
	if (!CachedHeightmap.IsSet())
	{
		Status = TEXT("Prepare a heightmap before spawning Landscape.");
		return;
	}
	FPNGResult Heightmap = MoveTemp(CachedHeightmap.GetValue());
	CachedHeightmap.Reset();
	bHasCachedHeightmap = false;
	// Called directly by the editor button, outside asynchronous pipeline continuations.
	auto Result = FSpawnLandscape(GetWorld(), true, bTrimLandscapePadding).Execute(MoveTemp(Heightmap), {});
	if (Result.GetStatus() == EImagePipelineResultStatus::Success)
	{
		auto Output = Result.TakeOutput();
		SpawnedLandscape = Output.Landscape;
		Status = FString::Printf(TEXT("Created Landscape: %d x %d samples"), Output.Resolution.X, Output.Resolution.Y);
		UE_LOG(LogTerrainDownloadActor, Log, TEXT("%s"), *Status);
	}
	else if (Result.GetStatus() == EImagePipelineResultStatus::Failure)
	{
		Status = Result.GetError().Message;
		UE_LOG(LogTerrainDownloadActor, Error, TEXT("%s"), *Status);
	}
	else Status = TEXT("Cancelled");
}

void ATerrainDownloadActor::CancelDownload()
{
	if (!ActiveRun.IsSet()) return;
	ActiveRun->Cancel();
	Status = TEXT("Cancelling terrain pipeline");
}

void ATerrainDownloadActor::Destroyed()
{
	CancelDownload();
	CachedHeightmap.Reset();
	bHasCachedHeightmap = false;
	Super::Destroyed();
}

void ATerrainDownloadActor::BeginDestroy()
{
	if (ActiveRun.IsSet()) ActiveRun->Cancel();
	Super::BeginDestroy();
}
