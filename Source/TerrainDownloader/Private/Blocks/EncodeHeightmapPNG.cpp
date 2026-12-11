#include "Blocks/EncodeHeightmapPNG.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include <limits>

#include "Pipeline/BlockParams.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "gdal_utils.h"
#include "cpl_string.h"
THIRD_PARTY_INCLUDES_END

FEncodeHeightmapPNG::FEncodeHeightmapPNG(FPNGParams InSettings) : Settings(MoveTemp(InSettings)) {}

TImagePipelineResult<FEncodeHeightmapPNG::FOutput> FEncodeHeightmapPNG::Execute(const FInput& Input, const FBlockContext& Context) const
{
	using FResult = TImagePipelineResult<FOutput>;
	// GDAL read APIs require a mutable C handle; writes target independent datasets.
	GDALDatasetH Source = const_cast<GDALDataset*>(Input.GetDataset());
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Source || GDALGetRasterCount(Source) != 1)
		return FResult::Failure({
			.Code = TEXT("InvalidRaster"), .Message = TEXT("PNG height encoding requires a single-band dataset.")
		});
	auto Bounds = Input.GetBounds();
	if (Bounds.GetStatus() != EImagePipelineResultStatus::Success)
		return FResult::Failure(Bounds.GetError());
	if (Settings.bSaveToFile && Settings.FilePath.IsEmpty())
		return FResult::Failure({
			.Code = TEXT("InvalidPNGPath"), .Message = TEXT("A destination PNG file path is required.")
		});
	const FString FilePath = Settings.bSaveToFile ? FPaths::ConvertRelativePathToFull(Settings.FilePath) : FString();
	if (Settings.bSaveToFile && !IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), true))
		return FResult::Failure({
			.Code = TEXT("PNGDirectoryFailed"), .Message = TEXT("Cannot create the PNG output directory.")
		});
	const int32 Width = GDALGetRasterXSize(Source);
	const int32 Height = GDALGetRasterYSize(Source);
	const int64 PixelCount = static_cast<int64>(Width) * Height;
	if (PixelCount <= 0 || PixelCount > MAX_int32)
		return FResult::Failure({
			.Code = TEXT("InvalidHeightBufferSize"),
			.Message = TEXT("The height raster exceeds the sample buffer limit.")
		});
	const GDALDriverH MemoryDriver = GDALGetDriverByName("MEM");
	const GDALDriverH PNGDriver = Settings.bSaveToFile ? GDALGetDriverByName("PNG") : nullptr;
	if (!MemoryDriver || (Settings.bSaveToFile && !PNGDriver))
		return FResult::Failure({
			.Code = TEXT("MissingPNGDriver"), .Message = TEXT("GDAL MEM and PNG drivers are required.")
		});
	FRasterDataset Prepared{static_cast<GDALDataset*>(GDALCreate(MemoryDriver, "", Width, Height, 1, GDT_Float64, nullptr))};
	if (!Prepared.GetDataset())
		return FResult::Failure({
			.Code = TEXT("PNGAllocationFailed"), .Message = TEXT("Cannot allocate the elevation raster for encoding.")
		});
	const GDALRasterBandH SourceBand = GDALGetRasterBand(Source, 1);
	const GDALRasterBandH MaskBand = GDALGetMaskBand(SourceBand);
	const GDALRasterBandH PreparedBand = GDALGetRasterBand(const_cast<GDALDataset*>(Prepared.GetDataset()), 1);
	constexpr double NoData = std::numeric_limits<double>::quiet_NaN();
	GDALSetRasterNoDataValue(PreparedBand, NoData);
	TArray<double> Values;
	TArray<uint8> Mask;
	Values.SetNumUninitialized(Width);
	Mask.SetNumUninitialized(Width);
	// Scan actual samples rather than cached or approximate GDAL statistics.
	// Normalize masked/nonfinite pixels to one NoData value for GDAL's scaler.
	auto ReadRow = [&](const int32 Row)
	{
		return GDALRasterIO(SourceBand, GF_Read, 0, Row, Width, 1, Values.GetData(), Width, 1, GDT_Float64, 0, 0) == CE_None
			&& MaskBand && GDALRasterIO(MaskBand, GF_Read, 0, Row, Width, 1, Mask.GetData(), Width, 1, GDT_Byte, 0, 0)
			== CE_None;
	};
	FHeightEncoding Encoding;
	bool HasValidHeight = false;
	for (int32 Row = 0; Row < Height; ++Row)
	{
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		if (!ReadRow(Row))
			return FResult::Failure({
				.Code = TEXT("PNGReadFailed"), .Message = TEXT("Cannot read elevation pixels or their validity mask.")
			});
		for (int32 Column = 0; Column < Width; ++Column)
		{
			const double Value = Values[Column];
			if (!Mask[Column] || !FMath::IsFinite(Value))
			{
				Values[Column] = NoData;
				continue;
			}
			if (!HasValidHeight)
			{
				Encoding.MinElevationMeters = Encoding.MaxElevationMeters = Value;
				HasValidHeight = true;
			}
			else
			{
				Encoding.MinElevationMeters = FMath::Min(Encoding.MinElevationMeters, Value);
				Encoding.MaxElevationMeters = FMath::Max(Encoding.MaxElevationMeters, Value);
			}
		}
		if (GDALRasterIO(PreparedBand, GF_Write, 0, Row, Width, 1, Values.GetData(), Width, 1, GDT_Float64, 0, 0) != CE_None)
			return FResult::Failure({
				.Code = TEXT("PNGWriteFailed"), .Message = TEXT("Cannot prepare elevation pixels for encoding.")
			});
	}
	if (!HasValidHeight)
		return FResult::Failure({
			.Code = TEXT("NoValidElevations"), .Message = TEXT("The cropped raster contains no valid elevations.")
		});
	const double Range = Encoding.MaxElevationMeters - Encoding.MinElevationMeters;
	if (!FMath::IsFinite(Range))
		return FResult::Failure({
			.Code = TEXT("InvalidHeightEncoding"),
			.Message = TEXT("The elevation range exceeds supported numeric limits.")
		});
	auto Number = [](double Value) { return FString::Printf(TEXT("%.17g"), Value); };
	// GDAL scales valid heights to 1..65535; constant rasters use 1.
	// Source NaN NoData is skipped, leaving zero. Omit output NoData metadata:
	// PNG encodes it as transparency, which is unsuitable for a Landscape heightmap.
	const TArray<FString> Arguments{
		TEXT("-of"), TEXT("MEM"), TEXT("-ot"), TEXT("UInt16"),
		TEXT("-scale"), Number(Encoding.MinElevationMeters), Number(Encoding.MaxElevationMeters),
		TEXT("1"), Range == 0 ? TEXT("1") : TEXT("65535"),
		TEXT("-a_nodata"), TEXT("none"), TEXT("-mask"), TEXT("none")
	};
	char** Argv = nullptr;
	for (const FString& Argument : Arguments) Argv = CSLAddString(Argv, TCHAR_TO_UTF8(*Argument));
	ON_SCOPE_EXIT { CSLDestroy(Argv); };
	GDALTranslateOptions* Options = GDALTranslateOptionsNew(Argv, nullptr);
	if (!Options)
		return FResult::Failure({
			.Code = TEXT("PNGOptionsFailed"), .Message = TEXT("Cannot initialize PNG encoding options.")
		});
	ON_SCOPE_EXIT { GDALTranslateOptionsFree(Options); };
	auto Cancellation = Context.Cancellation;
	GDALTranslateOptionsSetProgress(Options, [](double, const char*, void* UserData) -> int
	{
		return !static_cast<FCancellationToken*>(UserData)->IsCancellationRequested();
	}, &Cancellation);
	int UsageError = FALSE;
	FRasterDataset Encoded{static_cast<GDALDataset*>(GDALTranslate(
		"", const_cast<GDALDataset*>(Prepared.GetDataset()), Options, &UsageError))};
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Encoded.GetDataset() || UsageError)
		return FResult::Failure({.Code = TEXT("PNGEncodingFailed"), .Message = TEXT("Cannot encode UInt16 height samples.")});
	FOutput Output;
	Output.HeightData.SetNumUninitialized(static_cast<int32>(PixelCount));
	if (GDALRasterIO(GDALGetRasterBand(const_cast<GDALDataset*>(Encoded.GetDataset()), 1), GF_Read, 0, 0, Width, Height,
		Output.HeightData.GetData(), Width, Height, GDT_UInt16, 0, 0) != CE_None)
		return FResult::Failure({
			.Code = TEXT("HeightBufferReadFailed"), .Message = TEXT("Cannot read the encoded height samples.")
		});
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (Settings.bSaveToFile)
	{
		const FTCHARToUTF8 Path(*FilePath);
		FRasterDataset PNG{static_cast<GDALDataset*>(GDALCreateCopy(
			PNGDriver, Path.Get(), const_cast<GDALDataset*>(Encoded.GetDataset()), TRUE, nullptr,
			[](double, const char*, void* UserData) -> int
			{
				return !static_cast<FCancellationToken*>(UserData)->IsCancellationRequested();
			}, &Cancellation))};
		const bool bCreated{PNG.GetDataset() != nullptr};
		const auto CloseError = PNG.Close();
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		if (!bCreated || CloseError.IsSet())
			return FResult::Failure({
				.Code = TEXT("PNGWriteFailed"), .Message = TEXT("Cannot save the encoded heightmap as PNG.")
			});
	}
	Output.Bounds = Bounds.TakeOutput();
	Output.Width = Width;
	Output.Height = Height;
	Output.Encoding = Encoding;
	Context.Progress.Report(1.0, Settings.bSaveToFile
		                             ? TEXT("Prepared height samples and saved PNG")
		                             : TEXT("Prepared height samples in memory"));
	return FResult::Success(MoveTemp(Output));
}
