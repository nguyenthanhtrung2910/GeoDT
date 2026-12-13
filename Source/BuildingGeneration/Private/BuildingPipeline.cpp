#include "BuildingPipeline.h"

#include "Modules/ModuleManager.h"
#include <memory>

THIRD_PARTY_INCLUDES_START
#include "gdal_priv.h"
#include "ogrsf_frmts.h"
THIRD_PARTY_INCLUDES_END

bool FBuildingPipeline::ReadRing(const OGRLinearRing* Ring, const double UnitsToCm,
                                 FBuildingSplineRing& OutData) const
{
	if (!Ring || !Ring->get_IsClosed() || Ring->getNumPoints() < 4)
		return false;
	const int32 Count{Ring->getNumPoints() - 1};
	OutData.Points.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FVector Point{
			(Ring->getX(Index) - Params.Origin.X) * UnitsToCm,
			(Ring->getY(Index) - Params.Origin.Y) * UnitsToCm * (Params.bInvertY ? -1.0 : 1.0),
			Params.ElevationCm
		};
		if (Point.ContainsNaN())
			return false;
		OutData.Points.Add(Point);
	}
	return true;
}

bool FBuildingPipeline::ReadPolygon(const OGRPolygon& Polygon, const double UnitsToCm,
                                    FBuildingSplineFootprint& OutData) const
{
	if (!ReadRing(Polygon.getExteriorRing(), UnitsToCm, OutData.Exterior))
		return false;
	for (int32 Index = 0; Index < Polygon.getNumInteriorRings(); ++Index)
	{
		FBuildingSplineRing Ring{};
		if (!ReadRing(Polygon.getInteriorRing(Index), UnitsToCm, Ring))
			return false;
		OutData.Interiors.Add(MoveTemp(Ring));
	}
	return true;
}

FBuildingPipeline::FResult FBuildingPipeline::Run(const FBlockContext& Context)
{
	// Run from a thread where the wrapper has already been initialized.
	check(FModuleManager::Get().IsModuleLoaded("GDALBridge"));
	ClosePreparedDataset();
	Output.Reset();
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	Context.Progress.Report(0.0, TEXT("Reading building footprints"));
	auto Fail = [](FName Code, const FString& Message)
	{
		return FResult::Failure({.Code = Code, .Message = Message});
	};
	if (Params.FilePath.IsEmpty() || Params.LayerName.IsEmpty()
		|| !FMath::IsFinite(Params.Origin.X) || !FMath::IsFinite(Params.Origin.Y)
		|| !FMath::IsFinite(Params.ElevationCm))
		return Fail(TEXT("InvalidParameters"), TEXT("File, layer and finite placement coordinates are required."));

	OGRSpatialReference Target{};
	Target.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	if (Params.TargetCRS.IsEmpty()
		|| Target.SetFromUserInput(TCHAR_TO_UTF8(*Params.TargetCRS)) != OGRERR_NONE
		|| !Target.IsProjected())
		return Fail(
			TEXT("InvalidTargetCRS"), TEXT("A projected target CRS is required for centimeter spline coordinates."));
	const double UnitsToCm{Target.GetLinearUnits() * 100.0};
	if (!FMath::IsFinite(UnitsToCm) || UnitsToCm <= 0.0)
		return Fail(TEXT("InvalidTargetUnits"), TEXT("The target CRS must have finite positive linear units."));

	FString DatasetPath{Params.FilePath};
	if (const auto Error = PrepareOSM(DatasetPath); Error.IsSet())
		return Fail(Error->Code, Error->Message);
	Dataset = FVectorDataset{
		static_cast<GDALDataset*>(GDALOpenEx(
			TCHAR_TO_UTF8(*DatasetPath), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr))
	};
	GDALDataset* Opened{Dataset.GetDataset()};
	if (!Opened)
		return Fail(TEXT("OpenFailed"), UTF8_TO_TCHAR(CPLGetLastErrorMsg()));
	OGRLayer* Layer{Opened->GetLayerByName(TCHAR_TO_UTF8(*Params.LayerName))};
	if (!Layer)
		return Fail(TEXT("MissingLayer"), FString::Printf(TEXT("Layer '%s' was not found."), *Params.LayerName));
	if (Layer->SetAttributeFilter(Params.AttributeFilter.IsEmpty()
		                              ? nullptr
		                              : TCHAR_TO_UTF8(*Params.AttributeFilter)) != OGRERR_NONE)
		return Fail(TEXT("InvalidFilter"), UTF8_TO_TCHAR(CPLGetLastErrorMsg()));
	const OGRSpatialReference* LayerCRS{Layer->GetSpatialRef()};
	if (!LayerCRS)
		return Fail(TEXT("MissingSourceCRS"), TEXT("The vector layer has no coordinate reference system."));
	OGRSpatialReference Source{*LayerCRS};
	Source.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	const std::unique_ptr<OGRCoordinateTransformation, decltype(&OCTDestroyCoordinateTransformation)> Transform{
		OGRCreateCoordinateTransformation(&Source, &Target), &OCTDestroyCoordinateTransformation
	};
	if (!Transform)
		return Fail(TEXT("TransformFailed"), UTF8_TO_TCHAR(CPLGetLastErrorMsg()));

	TArray<FBuildingSplineFootprint> Footprints{};
	Layer->ResetReading();
	for (;;)
	{
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		CPLErrorReset();
		const std::unique_ptr<OGRFeature, decltype(&OGRFeature::DestroyFeature)> Feature{
			Layer->GetNextFeature(), &OGRFeature::DestroyFeature
		};
		if (!Feature)
		{
			if (CPLGetLastErrorType() >= CE_Failure)
				return Fail(TEXT("ReadFailed"), UTF8_TO_TCHAR(CPLGetLastErrorMsg()));
			break;
		}
		const OGRGeometry* Geometry{Feature->GetGeometryRef()};
		if (!Geometry || Geometry->IsEmpty())
			return Fail(TEXT("MissingGeometry"), TEXT("A filtered feature has no footprint geometry."));
		const auto Type{wkbFlatten(Geometry->getGeometryType())};
		if (Type != wkbPolygon && Type != wkbMultiPolygon)
			return Fail(TEXT("UnsupportedGeometry"), TEXT("Footprints must be polygons or multipolygons."));
		const std::unique_ptr<OGRGeometry> Converted{Geometry->clone()};
		if (Converted->transform(Transform.get()) != OGRERR_NONE)
			return Fail(TEXT("TransformFailed"), UTF8_TO_TCHAR(CPLGetLastErrorMsg()));
		TMap<FString, FString> Attributes{};
		for (int32 Index = 0; Index < Feature->GetFieldCount(); ++Index)
		{
			if (Feature->IsFieldSetAndNotNull(Index))
				Attributes.Add(UTF8_TO_TCHAR(Feature->GetFieldDefnRef(Index)->GetNameRef()),
				               UTF8_TO_TCHAR(Feature->GetFieldAsString(Index)));
		}
		const int32 PartCount{Type == wkbPolygon ? 1 : Converted->toMultiPolygon()->getNumGeometries()};
		for (int32 Index = 0; Index < PartCount; ++Index)
		{
			const OGRPolygon* Polygon{
				Type == wkbPolygon
					? Converted->toPolygon()
					: Converted->toMultiPolygon()->getGeometryRef(Index)
			};
			FBuildingSplineFootprint Footprint{.FeatureId = Feature->GetFID(), .Attributes = Attributes};
			if (!ReadPolygon(*Polygon, UnitsToCm, Footprint))
				return Fail(
					TEXT("InvalidRing"), TEXT("Footprint rings must be closed with at least three finite corners."));
			Footprints.Add(MoveTemp(Footprint));
		}
	}
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	Output.Emplace(MoveTemp(Footprints));
	Context.Progress.Report(1.0, TEXT("Building footprints ready"));
	return FResult::Success();
}
