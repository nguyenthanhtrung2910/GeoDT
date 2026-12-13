#include "BuildingPipeline.h"

#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include <memory>

THIRD_PARTY_INCLUDES_START
#include "cpl_conv.h"
#include "cpl_minixml.h"
#include "cpl_vsi.h"
THIRD_PARTY_INCLUDES_END

FBuildingPipeline::~FBuildingPipeline()
{
	ClosePreparedDataset();
}

void FBuildingPipeline::ClosePreparedDataset()
{
	Dataset.Close();
	if (!PreparedOSMPath.IsEmpty())
	{
		VSIUnlink(TCHAR_TO_UTF8(*PreparedOSMPath));
		PreparedOSMPath.Empty();
	}
}

TOptional<FBuildingPipelineError> FBuildingPipeline::PrepareOSM(FString& DatasetPath)
{
	if (!FPaths::GetExtension(DatasetPath).Equals(TEXT("osm"), ESearchCase::IgnoreCase)) return {};
	FString XML{};
	if (!FFileHelper::LoadFileToString(XML, *DatasetPath))
		return FBuildingPipelineError{.Code = TEXT("OSMReadFailed"), .Message = TEXT("Cannot read the OSM file.")};
	const std::unique_ptr<CPLXMLNode, decltype(&CPLDestroyXMLNode)> Tree{
		CPLParseXMLString(TCHAR_TO_UTF8(*XML)), &CPLDestroyXMLNode
	};
	CPLXMLNode* Root{Tree.get()};
	while (Root && (Root->eType != CXT_Element || FCStringAnsi::Strcmp(Root->pszValue, "osm") != 0))
		Root = Root->psNext;
	if (!Root)
		return FBuildingPipelineError{.Code = TEXT("InvalidOSM"), .Message = TEXT("Expected an OSM XML root.")};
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
					return FBuildingPipelineError{
						.Code = TEXT("ConflictingOSMNode"),
						.Message = TEXT("Conflicting coordinates for a shared OSM node.")
					};
				continue;
			}
			if (!Lat || !Lon)
				return FBuildingPipelineError{
					.Code = TEXT("MissingOSMNode"),
					.Message = TEXT(
						"A way references a missing node without inline coordinates. Export its referenced nodes too.")
				};
			double Latitude{}, Longitude{};
			if (!LexTryParseString(Latitude, UTF8_TO_TCHAR(Lat)) || !LexTryParseString(Longitude, UTF8_TO_TCHAR(Lon))
				|| !FMath::IsFinite(Latitude) || !FMath::IsFinite(Longitude)
				|| FMath::Abs(Latitude) > 90.0 || FMath::Abs(Longitude) > 180.0)
				return FBuildingPipelineError{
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
	PreparedOSMPath = TEXT("/vsimem/buildings_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".osm");
	VSILFILE* File{VSIFOpenL(TCHAR_TO_UTF8(*PreparedOSMPath), "wb")};
	if (!File || !Serialized)
	{
		if (File) VSIFCloseL(File);
		return FBuildingPipelineError{
			.Code = TEXT("OSMNormalizationFailed"), .Message = TEXT("Cannot prepare normalized OSM XML.")
		};
	}
	const SIZE_T Length{static_cast<SIZE_T>(FCStringAnsi::Strlen(Serialized))};
	const bool bWritten{VSIFWriteL(Serialized, 1, Length, File) == Length};
	const int CloseResult{VSIFCloseL(File)};
	if (!bWritten || CloseResult != 0)
		return FBuildingPipelineError{
			.Code = TEXT("OSMNormalizationFailed"), .Message = TEXT("Cannot write normalized OSM XML.")
		};
	DatasetPath = PreparedOSMPath;
	return {};
}
