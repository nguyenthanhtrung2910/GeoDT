#include "GDALDataset.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
THIRD_PARTY_INCLUDES_END

FGDALDataset::FGDALDataset(GDALDataset* Dataset)
	: OwnedDataset{Dataset}
{
}

FGDALDataset::~FGDALDataset()
{
	FGDALDataset::Close();
}

FGDALDataset::FGDALDataset(FGDALDataset&& Other) noexcept
	: OwnedDataset{Other.OwnedDataset}
{
	Other.OwnedDataset = nullptr;
}

FGDALDataset& FGDALDataset::operator=(FGDALDataset&& Other) noexcept
{
	if (this != &Other)
	{
		Close();
		OwnedDataset = Other.OwnedDataset;
		Other.OwnedDataset = nullptr;
	}
	return *this;
}

bool FGDALDataset::Close()
{
	GDALDataset* Dataset{OwnedDataset};
	OwnedDataset = nullptr;
	return !Dataset || GDALClose(Dataset) == CE_None;
}
