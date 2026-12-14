#include "Pipeline/RoadPipeline.h"
#include "Pipeline/RoadImportFilter.h"
#include "Internationalization/Regex.h"
#include "RoadPipelinePreset.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

#include "Modules/ModuleManager.h"
#include <memory>

THIRD_PARTY_INCLUDES_START
#include "cpl_conv.h"
#include "cpl_minixml.h"
#include "cpl_vsi.h"
#include "gdal_priv.h"
#include "ogrsf_frmts.h"
THIRD_PARTY_INCLUDES_END

bool FRoadPipeline::ReadLine(const OGRLineString& Line, double UnitsToCm, FRoadSplinePath& OutData) const
{
    const TArray<int64>* NodeIds{SourceWayNodeIds.Find(OutData.FeatureId)};
    const int32 Count{Line.getNumPoints()};
    if (Count < 2) return false;
    OutData.bClosedLoop = Count > 2 && Line.getX(0) == Line.getX(Count - 1)
        && Line.getY(0) == Line.getY(Count - 1);
    const int32 UniqueCount{Count - (OutData.bClosedLoop ? 1 : 0)};
    for (int32 Index = 0; Index < UniqueCount; ++Index)
    {
        const FVector Point{
            (Line.getX(Index) - Params.Origin.X) * UnitsToCm,
            (Line.getY(Index) - Params.Origin.Y) * UnitsToCm * (Params.bInvertY ? -1.0 : 1.0),
            Params.ElevationCm
        };
        if (Point.ContainsNaN()) return false;
        if (OutData.Points.IsEmpty() || !Point.Equals(OutData.Points.Last(), 0.001))
        {
            OutData.Points.Add(Point);
            OutData.NodeIds.Add(NodeIds && NodeIds->Num() == Count ? (*NodeIds)[Index] : 0);
        }
    }
    return OutData.Points.Num() >= (OutData.bClosedLoop ? 3 : 2);
}

FRoadPipeline::FResult FRoadPipeline::Run(const FBlockContext& Context)
{
	// Run from a thread where the wrapper has already been initialized.
	check(FModuleManager::Get().IsModuleLoaded("GDALBridge"));
	ClosePreparedDataset();
	Output.Reset();
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	Context.Progress.Report(0.0, TEXT("Reading road centerlines"));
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
	Dataset = FGDALDataset{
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

	TArray<FRoadSplinePath> Paths{};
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
			return Fail(TEXT("MissingGeometry"), TEXT("A filtered feature has no line geometry."));
		const auto Type{wkbFlatten(Geometry->getGeometryType())};
		if (Type != wkbLineString && Type != wkbMultiLineString)
			return Fail(TEXT("UnsupportedGeometry"), TEXT("Roads must be line strings or multi-line strings."));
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
		// GDAL's default OSM config puts these keys in an HSTORE field, not separate columns.
		for (const FString& Field : {FString{TEXT("other_tags")}, FString{TEXT("all_tags")}})
		{
			if (const FString* Tags = Attributes.Find(Field))
			{
				const FString Serialized{*Tags};
				const FRegexPattern Pattern{TEXT("\"(highway|name|bridge|tunnel|layer|oneway|lanes|width|surface|junction)\"=>\"((?:[^\"\\\\]|\\\\.)*)\"")};
				FRegexMatcher Matcher{Pattern, Serialized};
				while (Matcher.FindNext())
				{
					const FString Key{Matcher.GetCaptureGroup(1)};
					if (Attributes.Contains(Key)) continue;
					FString Value{Matcher.GetCaptureGroup(2)};
					Value.ReplaceInline(TEXT("\\\""), TEXT("\""));
					Value.ReplaceInline(TEXT("\\\\"), TEXT("\\"));
					Attributes.Add(Key, Value);
				}
			}
		}
		if (!IsGroundRoad(Attributes)) continue;
		const int32 PartCount{Type == wkbLineString ? 1 : Converted->toMultiLineString()->getNumGeometries()};
		for (int32 Index = 0; Index < PartCount; ++Index)
		{
            const OGRLineString* Line{
                Type == wkbLineString ? Converted->toLineString()
                    : Converted->toMultiLineString()->getGeometryRef(Index)
            };
            FRoadSplinePath Path{.FeatureId = Feature->GetFID(), .Attributes = Attributes};
            if (!ReadLine(*Line, UnitsToCm, Path))
                return Fail(TEXT("InvalidRoad"), TEXT("Roads require at least two distinct finite points; loops require three."));
			Paths.Add(MoveTemp(Path));
		}
	}
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	Output.Emplace(MoveTemp(Paths));
	Context.Progress.Report(1.0, TEXT("Road centerlines ready"));
	return FResult::Success();
}

TOptional<FPipelineError> FRoadPipeline::Configure(const UDataAsset& Preset)
{
	const URoadPipelinePreset* Settings{Cast<URoadPipelinePreset>(&Preset)};
	if (!Settings)
		return FPipelineError{.Code = TEXT("InvalidPreset"), .Message = TEXT("A RoadPipelinePreset is required.")};
	ClosePreparedDataset();
	Output.Reset();
	// CRS and origin are supplied by the selected landscape generator.
	Params.FilePath = Settings->OSMFile.FilePath.IsEmpty() ? FString{}
		: FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Settings->OSMFile.FilePath);
	Params.LayerName = Settings->LayerName;
	Params.AttributeFilter = Settings->AttributeFilter;
	Params.bInvertY = Settings->bInvertY;
	Params.ElevationCm = Settings->ElevationCm;
	return {};
}

FRoadPipeline::~FRoadPipeline()
{
	ClosePreparedDataset();
}

void FRoadPipeline::ClosePreparedDataset()
{
	Dataset.Close();
	SourceWayNodeIds.Reset();
	if (!PreparedOSMPath.IsEmpty())
	{
		VSIUnlink(TCHAR_TO_UTF8(*PreparedOSMPath));
		PreparedOSMPath.Empty();
	}
}

TOptional<FPipelineError> FRoadPipeline::PrepareOSM(FString& DatasetPath)
{
	if (!FPaths::GetExtension(DatasetPath).Equals(TEXT("osm"), ESearchCase::IgnoreCase)) return {};
	FString XML{};
	if (!FFileHelper::LoadFileToString(XML, *DatasetPath))
		return FPipelineError{.Code = TEXT("OSMReadFailed"), .Message = TEXT("Cannot read the OSM file.")};
	const std::unique_ptr<CPLXMLNode, decltype(&CPLDestroyXMLNode)> Tree{
		CPLParseXMLString(TCHAR_TO_UTF8(*XML)), &CPLDestroyXMLNode
	};
	CPLXMLNode* Root{Tree.get()};
	while (Root && (Root->eType != CXT_Element || FCStringAnsi::Strcmp(Root->pszValue, "osm") != 0))
		Root = Root->psNext;
	if (!Root)
		return FPipelineError{.Code = TEXT("InvalidOSM"), .Message = TEXT("Expected an OSM XML root.")};
	TMap<int64, CPLXMLNode*> Nodes{};
	TArray<CPLXMLNode*> Ways{}, Relations{};
	for (CPLXMLNode* Child = Root->psChild; Child; Child = Child->psNext)
	{
		if (Child->eType != CXT_Element) continue;
		if (FCStringAnsi::Strcmp(Child->pszValue, "node") == 0)
			Nodes.Add(FCStringAnsi::Atoi64(CPLGetXMLValue(Child, "id", "0")), Child);
		else if (FCStringAnsi::Strcmp(Child->pszValue, "way") == 0) Ways.Add(Child);
		else if (FCStringAnsi::Strcmp(Child->pszValue, "relation") == 0) Relations.Add(Child);
	}
    for (CPLXMLNode* Way : Ways)
    {
        TArray<int64>& References{SourceWayNodeIds.FindOrAdd(FCStringAnsi::Atoi64(CPLGetXMLValue(Way, "id", "0")))};
        for (CPLXMLNode* Ref = Way->psChild; Ref; Ref = Ref->psNext)
            if (Ref->eType == CXT_Element && FCStringAnsi::Strcmp(Ref->pszValue, "nd") == 0)
                References.Add(FCStringAnsi::Atoi64(CPLGetXMLValue(Ref, "ref", "0")));
    }
	bool bNormalize = false;
	for (CPLXMLNode* Way : Ways)
	{
		for (CPLXMLNode* Ref = Way->psChild; Ref; Ref = Ref->psNext)
		{
			if (Ref->eType != CXT_Element || FCStringAnsi::Strcmp(Ref->pszValue, "nd") != 0) continue;
			const char* Id{CPLGetXMLValue(Ref, "ref", "0")};
			const int64 NodeId{FCStringAnsi::Atoi64(Id)};
			const char* Lat{CPLGetXMLValue(Ref, "lat", nullptr)};
			const char* Lon{CPLGetXMLValue(Ref, "lon", nullptr)};
			if (CPLXMLNode** Existing = Nodes.Find(NodeId))
			{
				if (Lat && Lon && (FCStringAnsi::Atod(Lat) != FCStringAnsi::Atod(
						CPLGetXMLValue(*Existing, "lat", "nan"))
					|| FCStringAnsi::Atod(Lon) != FCStringAnsi::Atod(CPLGetXMLValue(*Existing, "lon", "nan"))))
					return FPipelineError{
						.Code = TEXT("ConflictingOSMNode"),
						.Message = TEXT("Conflicting coordinates for a shared OSM node.")
					};
				continue;
			}
			if (!Lat || !Lon)
				return FPipelineError{
					.Code = TEXT("MissingOSMNode"),
					.Message = TEXT(
						"A way references a missing node without inline coordinates. Export its referenced nodes too.")
				};
			double Latitude{}, Longitude{};
			if (!LexTryParseString(Latitude, UTF8_TO_TCHAR(Lat)) || !LexTryParseString(Longitude, UTF8_TO_TCHAR(Lon))
				|| !FMath::IsFinite(Latitude) || !FMath::IsFinite(Longitude)
				|| FMath::Abs(Latitude) > 90.0 || FMath::Abs(Longitude) > 180.0)
				return FPipelineError{
					.Code = TEXT("InvalidOSMCoordinate"), .Message = TEXT("An inline node coordinate is invalid.")
				};
			CPLXMLNode* Node{CPLCreateXMLNode(Root, CXT_Element, "node")};
			CPLAddXMLAttributeAndValue(Node, "id", Id);
			CPLAddXMLAttributeAndValue(Node, "lat", Lat);
			CPLAddXMLAttributeAndValue(Node, "lon", Lon);
			Nodes.Add(NodeId, Node);
			bNormalize = true;
		}
	}
	if (!bNormalize) return {};
	// GDAL's default OSM index expects increasing node IDs, before ways and relations.
	Nodes.KeySort([](int64 A, int64 B) { return A < B; });
	for (const auto& Entry : Nodes) CPLRemoveXMLChild(Root, Entry.Value);
	for (CPLXMLNode* Way : Ways) CPLRemoveXMLChild(Root, Way);
	for (CPLXMLNode* Relation : Relations) CPLRemoveXMLChild(Root, Relation);
	auto ById = [](const CPLXMLNode& A, const CPLXMLNode& B)
	{
		return FCStringAnsi::Atoi64(CPLGetXMLValue(&A, "id", "0")) <
			FCStringAnsi::Atoi64(CPLGetXMLValue(&B, "id", "0"));
	};
	Ways.Sort(ById);
	Relations.Sort(ById);
	for (const auto& Entry : Nodes) CPLAddXMLChild(Root, Entry.Value);
	for (CPLXMLNode* Way : Ways) CPLAddXMLChild(Root, Way);
	for (CPLXMLNode* Relation : Relations) CPLAddXMLChild(Root, Relation);
	char* Serialized{CPLSerializeXMLTree(Tree.get())};
	ON_SCOPE_EXIT { CPLFree(Serialized); };
	PreparedOSMPath = TEXT("/vsimem/roads_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".osm");
	VSILFILE* File{VSIFOpenL(TCHAR_TO_UTF8(*PreparedOSMPath), "wb")};
	if (!File || !Serialized)
	{
		if (File) VSIFCloseL(File);
		return FPipelineError{
			.Code = TEXT("OSMNormalizationFailed"), .Message = TEXT("Cannot prepare normalized OSM XML.")
		};
	}
	const SIZE_T Length{static_cast<SIZE_T>(FCStringAnsi::Strlen(Serialized))};
	const bool bWritten{VSIFWriteL(Serialized, 1, Length, File) == Length};
	const int CloseResult{VSIFCloseL(File)};
	if (!bWritten || CloseResult != 0)
		return FPipelineError{
			.Code = TEXT("OSMNormalizationFailed"), .Message = TEXT("Cannot write normalized OSM XML.")
		};
	DatasetPath = PreparedOSMPath;
	return {};
}
