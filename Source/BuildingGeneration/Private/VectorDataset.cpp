#include "VectorDataset.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
THIRD_PARTY_INCLUDES_END

FVectorDataset::FVectorDataset(GDALDataset* Dataset) : OwnedDataset{Dataset}
{
}

FVectorDataset::~FVectorDataset()
{
	Close();
}

FVectorDataset::FVectorDataset(FVectorDataset&& Other) noexcept : OwnedDataset{Other.OwnedDataset}
{
	Other.OwnedDataset = nullptr;
}

FVectorDataset& FVectorDataset::operator=(FVectorDataset&& Other) noexcept
{
	if (this != &Other)
	{
		Close();
		OwnedDataset = Other.OwnedDataset;
		Other.OwnedDataset = nullptr;
	}
	return *this;
}

bool FVectorDataset::Close()
{
	GDALDataset* Dataset{OwnedDataset};
	OwnedDataset = nullptr;
	return !Dataset || GDALClose(Dataset) == CE_None;
}
