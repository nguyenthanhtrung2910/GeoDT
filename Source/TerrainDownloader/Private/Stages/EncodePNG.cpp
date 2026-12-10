#include "Stages/EncodePNG.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include <limits>

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "gdal_utils.h"
#include "cpl_string.h"
THIRD_PARTY_INCLUDES_END

FEncodePNG::FEncodePNG(FPNGSettings InSettings) : Settings(MoveTemp(InSettings)) {}

TTerrainResult<FEncodePNG::FOutput> FEncodePNG::Execute(const FInput& Input, const FStageContext& Context) const
{
	using FResult = TTerrainResult<FOutput>;
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Input.Dataset || GDALGetRasterCount(Input.Dataset) != 1)
		return FResult::Failure({
			.Code = TEXT("InvalidRaster"), .Message = TEXT("PNG height encoding requires a single-band dataset.")
		});
	if (Settings.FilePath.IsEmpty())
		return FResult::Failure({
			.Code = TEXT("InvalidPNGPath"), .Message = TEXT("A destination PNG file path is required.")
		});
	const FString FilePath = FPaths::ConvertRelativePathToFull(Settings.FilePath);
	if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), true))
		return FResult::Failure({
			.Code = TEXT("PNGDirectoryFailed"), .Message = TEXT("Cannot create the PNG output directory.")
		});
	const int32 Width = GDALGetRasterXSize(Input.Dataset);
	const int32 Height = GDALGetRasterYSize(Input.Dataset);
	const GDALDriverH MemoryDriver = GDALGetDriverByName("MEM");
	if (const GDALDriverH PNGDriver = GDALGetDriverByName("PNG"); !MemoryDriver || !PNGDriver)
		return FResult::Failure({.Code = TEXT("MissingPNGDriver"), .Message = TEXT("GDAL MEM and PNG drivers are required.")});
	const GDALDatasetH Prepared = GDALCreate(MemoryDriver, "", Width, Height, 1, GDT_Float64, nullptr);
	if (!Prepared)
		return FResult::Failure({.Code = TEXT("PNGAllocationFailed"), .Message = TEXT("Cannot allocate the elevation raster for encoding.")});
	ON_SCOPE_EXIT { GDALClose(Prepared); };
	const GDALRasterBandH SourceBand = GDALGetRasterBand(Input.Dataset, 1);
	const GDALRasterBandH MaskBand = GDALGetMaskBand(SourceBand);
	const GDALRasterBandH PreparedBand = GDALGetRasterBand(Prepared, 1);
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
			&& MaskBand && GDALRasterIO(MaskBand, GF_Read, 0, Row, Width, 1, Mask.GetData(), Width, 1, GDT_Byte, 0, 0) == CE_None;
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
			return FResult::Failure({.Code = TEXT("PNGWriteFailed"), .Message = TEXT("Cannot prepare elevation pixels for encoding.")});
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
	// Source NaN NoData is skipped and filled with output NoData zero.
	const TArray<FString> Arguments{
		TEXT("-of"), TEXT("PNG"), TEXT("-ot"), TEXT("UInt16"),
		TEXT("-scale"), Number(Encoding.MinElevationMeters), Number(Encoding.MaxElevationMeters),
		TEXT("1"), Range == 0 ? TEXT("1") : TEXT("65535"),
		TEXT("-a_nodata"), TEXT("0"), TEXT("-mask"), TEXT("none")
	};
	char** Argv = nullptr;
	for (const FString& Argument : Arguments) Argv = CSLAddString(Argv, TCHAR_TO_UTF8(*Argument));
	ON_SCOPE_EXIT { CSLDestroy(Argv); };
	GDALTranslateOptions* Options = GDALTranslateOptionsNew(Argv, nullptr);
	if (!Options)
		return FResult::Failure({.Code = TEXT("PNGOptionsFailed"), .Message = TEXT("Cannot initialize PNG encoding options.")});
	ON_SCOPE_EXIT { GDALTranslateOptionsFree(Options); };
	const FTCHARToUTF8 Path(*FilePath);
	auto Cancellation = Context.Cancellation;
	GDALTranslateOptionsSetProgress(Options, [](double, const char*, void* UserData) -> int
	{
		return !static_cast<FCancellationToken*>(UserData)->IsCancellationRequested();
	}, &Cancellation);
	int UsageError = FALSE;
	const GDALDatasetH PNG = GDALTranslate(Path.Get(), Prepared, Options, &UsageError);
	const CPLErr CloseResult = PNG ? GDALClose(PNG) : CE_Failure;
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!PNG || UsageError || CloseResult != CE_None)
		return FResult::Failure({.Code = TEXT("PNGEncodingFailed"), .Message = TEXT("Cannot encode the heightmap as PNG.")});
	FOutput Output;
	Output.FilePath = FilePath;
	Output.Bounds = Input.Bounds;
	Output.Width = Width;
	Output.Height = Height;
	Output.Encoding = Encoding;
	Context.Progress.Report(1.0, TEXT("Wrote PNG file"));
	return FResult::Success(MoveTemp(Output));
}
