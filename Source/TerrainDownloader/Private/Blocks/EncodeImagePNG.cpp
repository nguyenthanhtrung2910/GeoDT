#include "Blocks/EncodeImagePNG.h"
#include "Pipeline/ImagePipeline.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
THIRD_PARTY_INCLUDES_END

FEncodeImagePNG::FEncodeImagePNG(FImagePipeline& InPipeline, FImagePNGParams InSettings)
	: IImagePipelineBlock{InPipeline}, Settings{MoveTemp(InSettings)}
{
}

TImagePipelineResult<void> FEncodeImagePNG::Execute(const FBlockContext& Context) const
{
	using FResult = TImagePipelineResult<void>;
	auto& Input = Pipeline.Cropped;
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	// GDAL's C API takes mutable handles even when reading the source.
	const GDALDatasetH Source = Input.GetDataset();
	if (!Source || (GDALGetRasterCount(Source) != 3 && GDALGetRasterCount(Source) != 4))
		return FResult::Failure({
			.Code = TEXT("InvalidImageRaster"), .Message = TEXT("Image PNG requires RGB or RGBA bands.")
		});
	const GDALDataType Type = GDALGetRasterDataType(GDALGetRasterBand(Source, 1));
	for (int32 Band = 1; Band <= GDALGetRasterCount(Source); ++Band)
		if ((Type != GDT_Byte && Type != GDT_UInt16) || GDALGetRasterDataType(GDALGetRasterBand(Source, Band)) != Type)
			return FResult::Failure({
				.Code = TEXT("UnsupportedImageType"), .Message = TEXT("PNG image bands must all be Byte or all UInt16.")
			});
	auto Bounds = Input.GetBounds();
	if (Bounds.GetStatus() != EImagePipelineResultStatus::Success) return FResult::Failure(Bounds.GetError());
	if (Settings.FilePath.IsEmpty())
		return FResult::Failure(
			{.Code = TEXT("InvalidPNGPath"), .Message = TEXT("A destination PNG path is required.")});
	const FString FilePath = FPaths::ConvertRelativePathToFull(Settings.FilePath);
	const GDALDriverH Driver = GDALGetDriverByName("PNG");
	if (!Driver)
		return FResult::Failure({.Code = TEXT("MissingPNGDriver"), .Message = TEXT("GDAL PNG driver is unavailable.")});
	if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), true))
		return FResult::Failure({
			.Code = TEXT("PNGDirectoryFailed"), .Message = TEXT("Cannot create the PNG output directory.")
		});
	auto Cancellation = Context.Cancellation;
	const FTCHARToUTF8 PathUtf8{*FilePath};
	bool bComplete{};
	// The PNG owner closes before this cleanup, including on cancellation.
	ON_SCOPE_EXIT { if (!bComplete) GDALDeleteDataset(Driver, PathUtf8.Get()); };
	FRasterDataset PNG{
		static_cast<GDALDataset*>(GDALCreateCopy(Driver, PathUtf8.Get(), Source, TRUE, nullptr,
		                                         [](double, const char*, void* UserData) -> int
		                                         {
			                                         return !static_cast<FCancellationToken*>(UserData)->
				                                         IsCancellationRequested();
		                                         }, &Cancellation))
	};
	const bool bCreated{PNG.GetDataset() != nullptr};
	const auto CloseError = PNG.Close();
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!bCreated || CloseError.IsSet())
		return FResult::Failure({.Code = TEXT("PNGWriteFailed"), .Message = TEXT("Cannot save the imagery PNG.")});
	bComplete = true;
	Pipeline.Imagery.Emplace(FImageryResult{
		.FilePath = FilePath,
		.Bounds = Bounds.TakeOutput(),
		.Resolution = FIntPoint{GDALGetRasterXSize(Source), GDALGetRasterYSize(Source)},
	});
	return FResult::Success();
}
