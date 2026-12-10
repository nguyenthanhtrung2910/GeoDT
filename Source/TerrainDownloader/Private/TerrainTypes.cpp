#include "TerrainTypes.h"

FGeoBounds FGeoArea::ToBounds() const
{
	return {CoordinateReferenceSystem,
		CenterX - HalfExtentX, CenterY - HalfExtentY,
		CenterX + HalfExtentX, CenterY + HalfExtentY};
}

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
THIRD_PARTY_INCLUDES_END

FRasterDataset::~FRasterDataset()
{
	CloseDataset();
}

void FRasterDataset::CloseDataset()
{
	if (Dataset) GDALClose(Dataset);
	Dataset = nullptr;
}

FRasterDataset::FRasterDataset(FRasterDataset&& Other) noexcept
	: Bounds(MoveTemp(Other.Bounds)), Dataset(Other.Dataset)
{
	Other.Dataset = nullptr;
}

FRasterDataset& FRasterDataset::operator=(FRasterDataset&& Other) noexcept
{
	if (this != &Other)
	{
		CloseDataset();
		Bounds = MoveTemp(Other.Bounds);
		Dataset = Other.Dataset;
		Other.Dataset = nullptr;
	}
	return *this;
}

FTile::~FTile()
{
	CloseDataset();
}

FTile& FTile::operator=(FTile&& Other) noexcept
{
	if (this != &Other)
	{
		FRasterDataset::operator=(MoveTemp(Other));
		Id = Other.Id;
		Url = MoveTemp(Other.Url);
		DownloadedBytes = MoveTemp(Other.DownloadedBytes);
	}
	return *this;
}

FMosaic::~FMosaic()
{
	// Close our VRT before releasing the source tiles that it references.
	CloseDataset();
}

FMosaic& FMosaic::operator=(FMosaic&& Other) noexcept
{
	if (this != &Other)
	{
		FRasterDataset::operator=(MoveTemp(Other));
		SourceTiles = MoveTemp(Other.SourceTiles);
	}
	return *this;
}

FCroppedMosaic::~FCroppedMosaic()
{
	CloseDataset();
}

FCroppedMosaic& FCroppedMosaic::operator=(FCroppedMosaic&& Other) noexcept
{
	if (this != &Other)
	{
		FRasterDataset::operator=(MoveTemp(Other));
		Width = Other.Width;
		Height = Other.Height;
	}
	return *this;
}

bool FGeoArea::IsValid() const
{
	return !CoordinateReferenceSystem.TrimStartAndEnd().IsEmpty()
		&& FMath::IsFinite(CenterX) && FMath::IsFinite(CenterY)
		&& FMath::IsFinite(HalfExtentX) && FMath::IsFinite(HalfExtentY)
		&& HalfExtentX > 0.0 && HalfExtentY > 0.0
		&& FMath::IsFinite(CenterX - HalfExtentX) && FMath::IsFinite(CenterX + HalfExtentX)
		&& FMath::IsFinite(CenterY - HalfExtentY) && FMath::IsFinite(CenterY + HalfExtentY)
		&& CenterX - HalfExtentX < CenterX + HalfExtentX
		&& CenterY - HalfExtentY < CenterY + HalfExtentY;
}

bool FGeoBounds::IsValid() const
{
	return !CoordinateReferenceSystem.TrimStartAndEnd().IsEmpty()
		&& FMath::IsFinite(MinX) && FMath::IsFinite(MinY)
		&& FMath::IsFinite(MaxX) && FMath::IsFinite(MaxY)
		&& MinX < MaxX && MinY < MaxY;
}
