#include "LandscapeGenerator.h"
#include "ImagePipelinePreset.h"
#include "Pipeline/HeightmapPipeline.h"
#include "Pipeline/ImageryPipeline.h"
#include "SpawnLandscape.h"
#include "Components/SceneComponent.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLandscapeGenerator, Log, All);

ALandscapeGenerator::ALandscapeGenerator()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void ALandscapeGenerator::GenerateLandscape()
{
	check(IsInGameThread());
	if (bIsRunning)
		return;
    if (!Preset) { Status = TEXT("Assign an ImagePipelinePreset first."); return; }
    const FGeoBounds Bounds{Preset->GetBounds()};
    if (!Bounds.IsValid() || Preset->TileUrlTemplate.IsEmpty() || (Preset->bSavePNGToFile && Preset->OutputFilePath.IsEmpty())
        || Preset->ZoomLevel < 0 || Preset->ZoomLevel > 30 || Preset->MaxConcurrentRequests <= 0 || Preset->MaxRetries < 0
        || !FMath::IsFinite(Preset->TimeoutSeconds) || Preset->TimeoutSeconds <= 0 || Preset->MaxDownloadedMiB <= 0)
    { Status = TEXT("Invalid bounds, heightmap or download settings."); return; }
    if (Preset->bDownloadImagery && (Preset->ImageryTileUrlTemplate.IsEmpty() || Preset->ImageryOutputFilePath.IsEmpty()
        || Preset->ImageryZoomLevel < 0 || Preset->ImageryZoomLevel > 30))
    { Status = TEXT("Invalid imagery settings."); return; }
    auto DownloadParams = [this](const FString& Url)
    {
        return FDownloadParams{.ServiceUrl = Url, .MaxConcurrentRequests = Preset->MaxConcurrentRequests,
            .MaxRetries = Preset->MaxRetries, .TimeoutSeconds = Preset->TimeoutSeconds,
            .MaxResidentBytes = static_cast<int64>(Preset->MaxDownloadedMiB) * 1024 * 1024};
    };
    auto OutputPath = [](const FString& Path)
    { return FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Path) : Path; };
    const bool bSave = Preset->bSavePNGToFile;
    const FString HeightPath = OutputPath(Preset->OutputFilePath);
    const auto HeightPipeline = MakeShared<FHeightmapPipeline, ESPMode::ThreadSafe>(
        FTileParams{.Level = Preset->ZoomLevel, .Bounds = Bounds}, DownloadParams(Preset->TileUrlTemplate),
        FPNGParams{.bSaveToFile = bSave, .FilePath = HeightPath});
    // Snapshot one requested area for both pipelines before starting work.
    TSharedPtr<FImageryPipeline, ESPMode::ThreadSafe> ImagePipeline;
    if (Preset->bDownloadImagery) ImagePipeline = MakeShared<FImageryPipeline, ESPMode::ThreadSafe>(
        FTileParams{.Level = Preset->ImageryZoomLevel, .Bounds = Bounds}, DownloadParams(Preset->ImageryTileUrlTemplate),
        FImagePNGParams{.FilePath = OutputPath(Preset->ImageryOutputFilePath)});
	const int32 StageCount = ImagePipeline ? 15 : 8;
	const bool bTrim = bTrimLandscapePadding;
	bIsRunning = true;
	Progress = 0;
	Status = TEXT("Preparing heightmap");
	Resolution = ImageryResolution = FIntPoint{};
	SavedFilePath.Empty();
	ImagerySavedFilePath.Empty();
	MinElevationMeters = MaxElevationMeters = 0;
	ActiveCancellation.Emplace();
	const auto Cancellation = ActiveCancellation->GetToken();
	const TWeakObjectPtr<ALandscapeGenerator> WeakThis{this};
	const auto OnProgress = FTerrainProgressCallback::CreateLambda([WeakThis](double Fraction, const FString& Message)
	{
		if (auto* Actor = WeakThis.Get(); Actor && Actor->bIsRunning && !Actor->IsActorBeingDestroyed())
		{
			Actor->Progress = Fraction;
			Actor->Status = Message;
		}
	});
	const auto HeightProgress = FTerrainProgressCallback::CreateLambda(
		[OnProgress, StageCount](const double Fraction, const FString& Message)
		{
			OnProgress.ExecuteIfBound(Fraction * 7.0 / StageCount, Message);
		});
	HeightPipeline->AsyncRun({.Cancellation = Cancellation, .Progress = FStageProgressReporter{HeightProgress, 0, 1}},
	                         [WeakThis, Cancellation, bTrim, bSave, HeightPath, StageCount, OnProgress, ImagePipeline](
		                         TImagePipelineResult<FHeightMapResult>& Result)
	                         {
		                         check(IsInGameThread());
		                         auto* Actor = WeakThis.Get();
		                         if (!Actor || Actor->IsActorBeingDestroyed()) return;
		                         if (Result.GetStatus() != EImagePipelineResultStatus::Success)
		                         {
			                         Actor->FinishRun(Result.GetStatus(),
			                                          Result.GetStatus() == EImagePipelineResultStatus::Failure
				                                          ? &Result.GetError()
				                                          : nullptr);
			                         return;
		                         }
		                         const auto Heightmap = Result.TakeOutput();
		                         auto Spawned = FSpawnLandscape{Actor->GetWorld(), true, bTrim}.Execute(Heightmap,
			                         {
				                         .Cancellation = Cancellation,
				                         .Progress = FStageProgressReporter{OnProgress, 7, StageCount}
			                         });
		                         if (Spawned.GetStatus() != EImagePipelineResultStatus::Success)
		                         {
			                         Actor->FinishRun(Spawned.GetStatus(),
			                                          Spawned.GetStatus() == EImagePipelineResultStatus::Failure
				                                          ? &Spawned.GetError()
				                                          : nullptr);
			                         return;
		                         }
		                         const auto Landscape = Spawned.TakeOutput();
		                         Actor->SpawnedLandscape = Landscape.Landscape;
		                         Actor->Resolution = Landscape.Resolution;
		                         Actor->MinElevationMeters = Heightmap.MinElevationMeters;
		                         Actor->MaxElevationMeters = Heightmap.MaxElevationMeters;
		                         if (bSave) Actor->SavedFilePath = HeightPath;
		                         Actor->Status = TEXT("Created Landscape");
		                         if (!ImagePipeline)
		                         {
			                         Actor->FinishRun(EImagePipelineResultStatus::Success);
			                         return;
		                         }
		                         Actor->Status = TEXT("Created Landscape; downloading imagery");
		                         const auto ImageProgress = FTerrainProgressCallback::CreateLambda(
			                         [OnProgress](const double Fraction, const FString& Message)
			                         {
				                         OnProgress.ExecuteIfBound((8.0 + Fraction * 7.0) / 15.0, Message);
			                         });
		                         ImagePipeline->AsyncRun({
			                                                 .Cancellation = Cancellation,
			                                                 .Progress = FStageProgressReporter{ImageProgress, 0, 1}
		                                                 },
		                                                 [WeakThis](TImagePipelineResult<FImageryResult>& ImageResult)
		                                                 {
			                                                 check(IsInGameThread());
			                                                 auto* Generator = WeakThis.Get();
			                                                 if (!Generator || Generator->IsActorBeingDestroyed())
				                                                 return;
			                                                 if (ImageResult.GetStatus() ==
				                                                 EImagePipelineResultStatus::Success)
			                                                 {
				                                                 const auto Image = ImageResult.TakeOutput();
				                                                 Generator->ImageryResolution = Image.Resolution;
				                                                 Generator->ImagerySavedFilePath = Image.FilePath;
				                                                 Generator->Status = TEXT(
					                                                 "Created Landscape and saved imagery");
			                                                 }
			                                                 Generator->FinishRun(
				                                                 ImageResult.GetStatus(),
				                                                 ImageResult.GetStatus() ==
				                                                 EImagePipelineResultStatus::Failure
					                                                 ? &ImageResult.GetError()
					                                                 : nullptr);
		                                                 });
	                         });
}

void ALandscapeGenerator::FinishRun(const EImagePipelineResultStatus ResultStatus, const FImagePipelineError* Error)
{
	ActiveCancellation.Reset();
	bIsRunning = false;
	if (ResultStatus == EImagePipelineResultStatus::Success) Progress = 1;
	else if (ResultStatus == EImagePipelineResultStatus::Cancelled) Status = TEXT("Cancelled");
	else if (Error)
	{
		Status = Error->Code.ToString() + TEXT(": ") + Error->Message;
		UE_LOG(LogLandscapeGenerator, Error, TEXT("%s"), *Status);
	}
}

void ALandscapeGenerator::CancelDownload()
{
	if (ActiveCancellation.IsSet())
	{
		ActiveCancellation->Cancel();
		Status = TEXT("Cancelling generation");
	}
}

void ALandscapeGenerator::Destroyed()
{
	CancelDownload();
	Super::Destroyed();
}

void ALandscapeGenerator::BeginDestroy()
{
	if (ActiveCancellation.IsSet()) ActiveCancellation->Cancel();
	Super::BeginDestroy();
}
