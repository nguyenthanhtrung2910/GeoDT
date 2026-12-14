#include "RoadGenerator.h"
#include "Pipeline/RoadImportFilter.h"

#include "ImagePipelinePreset.h"
#include "LandscapeGenerator.h"
#include "ScopedTransaction.h"

void ARoadGenerator::GenerateOverpassQuery()
{
	check(IsInGameThread());
	const FScopedTransaction Transaction{
		NSLOCTEXT("RoadGeneration", "OverpassQuery", "Generate Overpass road query")
	};
	Modify();
	OverpassQuery.Empty();
	if (!IsValid(LandscapeGenerator) || !IsValid(LandscapeGenerator->HeightmapPreset))
	{
		Status = TEXT("Assign a LandscapeGenerator with a heightmap preset to calculate the query area.");
		return;
	}
	FGeoBounds Bounds{LandscapeGenerator->HeightmapPreset->GetBounds()};
	if (const auto Error = Bounds.ConvertToCRS(TEXT("EPSG:4326")); Error.IsSet())
	{
		Status = Error->Code.ToString() + TEXT(": ") + Error->Message;
		return;
	}
	if (!Bounds.IsValid() || Bounds.MinY < -90.0 || Bounds.MaxY > 90.0
		|| Bounds.MinX < -180.0 || Bounds.MaxX > 180.0)
	{
		Status = TEXT("Query bounds must be a valid latitude/longitude rectangle without crossing the antimeridian.");
		return;
	}
	// Overpass uses south, west, north, east. Round outward to preserve area coverage.
	constexpr double Precision{10000000.0};
	const FString BBox{
		FString::Printf(TEXT("%.7f,%.7f,%.7f,%.7f"),
		                FMath::FloorToDouble(Bounds.MinY * Precision) / Precision,
		                FMath::FloorToDouble(Bounds.MinX * Precision) / Precision,
		                FMath::CeilToDouble(Bounds.MaxY * Precision) / Precision,
		                FMath::CeilToDouble(Bounds.MaxX * Precision) / Precision)
	};
    OverpassQuery = FString::Printf(TEXT(
        "[out:xml][timeout:60];\n"
        "(\n"
        "  way[\"highway\"~\"%s\"](%s);\n"
        "  - (\n"
        "    way[\"bridge\"][\"bridge\"!~\"^(no|false|0)$\"](%s);\n"
        "    way[\"tunnel\"][\"tunnel\"!~\"^(no|false|0)$\"](%s);\n"
        "  );\n"
        ");\n"
        "(._; >;);\n"
        "out body;\n"), *GroundRoadHighwayPattern(), *BBox, *BBox, *BBox);
	MarkPackageDirty();
	Status = TEXT("Overpass query ready for the heightmap preset area. Copy it from Roads | Overpass.");
}
