#include "TerrainDownloadActor.h"
#include "Components/SceneComponent.h"
#include "Misc/Paths.h"
#include "Pipeline/TerrainPipeline.h"
#include "Stages/PlanTiles.h"
#include "Stages/DownloadTiles.h"
#include "Stages/OpenTiles.h"
#include "Stages/BuildMosaic.h"
#include "Stages/CropRaster.h"
#include "Stages/EncodePNG.h"
#include "Landscape.h"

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
	const FDownloadSettings DownloadSettings{
		.MaxConcurrentRequests = MaxConcurrentRequests, .MaxRetries = MaxRetries,
		.TimeoutSeconds = TimeoutSeconds, .MaxResidentBytes = static_cast<int64>(MaxDownloadedMiB) * 1024 * 1024
	};
	auto Pipeline = MakeTerrainPipeline<FGeoBounds>()
		.Then(FPlanTiles({.ServiceUrl = TileUrlTemplate, .Level = ZoomLevel}))
		.Then(FDownloadTiles(DownloadSettings), EStageExecutor::GameThread)
		.Then(FOpenTiles())
		.Then(FBuildMosaic())
		.Then(FCropRaster({.Bounds = Bounds}))
		.Then(FEncodePNG({.bSaveToFile = bSavePNGToFile, .FilePath = FilePath}))
		.Then(FSpawnLandscape(GetWorld(), bSpawnLandscape, bTrimLandscapePadding), EStageExecutor::GameThread);

	bIsRunning = true;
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
	ActiveRun->TakeCompletion().Next([WeakThis](TTerrainResult<FSpawnLandscapeResult> Result) mutable
	{
		// Completion may originate on a worker; UObject properties are updated only here.
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Result = MoveTemp(Result)]() mutable
		{
			ATerrainDownloadActor* Actor = WeakThis.Get();
			if (!Actor) return;
			Actor->ActiveRun.Reset();
			Actor->bIsRunning = false;
			if (Result.GetStatus() == ETerrainResultStatus::Success)
			{
				FSpawnLandscapeResult SpawnResult = Result.TakeOutput();
				Actor->SpawnedLandscape = SpawnResult.Landscape;
				Actor->MinElevationMeters = SpawnResult.Encoding.MinElevationMeters;
				Actor->MaxElevationMeters = SpawnResult.Encoding.MaxElevationMeters;
				Actor->Progress = 1.0;
				Actor->Status = TEXT("Terrain pipeline completed");
				if (SpawnResult.Landscape.IsValid())
					Actor->Status = FString::Printf(TEXT("Created Landscape: %d x %d samples"), SpawnResult.Resolution.X, SpawnResult.Resolution.Y);
				UE_LOG(LogTerrainDownloadActor, Log, TEXT("%s"), *Actor->Status);
			}
			else if (Result.GetStatus() == ETerrainResultStatus::Failure)
			{
				const FTerrainError& Error = Result.GetError();
				Actor->Status = FString::Printf(TEXT("%s: %s"), *Error.Code.ToString(), *Error.Message);
				UE_LOG(LogTerrainDownloadActor, Error, TEXT("%s"), *Actor->Status);
			}
			else Actor->Status = TEXT("Cancelled");
		});
	});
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
	Super::Destroyed();
}

void ATerrainDownloadActor::BeginDestroy()
{
	if (ActiveRun.IsSet()) ActiveRun->Cancel();
	Super::BeginDestroy();
}
