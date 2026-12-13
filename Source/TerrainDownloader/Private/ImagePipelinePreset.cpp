#include "ImagePipelinePreset.h"

FGeoBounds UImagePipelinePreset::GetBounds() const
{
	return AreaInput == EImagePipelineAreaInput::Area
		                          ? FGeoArea{
			                          .CoordinateReferenceSystem = CoordinateReferenceSystem, .CenterX = Center.X,
			                          .CenterY = Center.Y, .HalfExtentX = HalfExtent.X, .HalfExtentY = HalfExtent.Y
		                          }.ToBounds()
		                          : FGeoBounds{
			                          .CoordinateReferenceSystem = CoordinateReferenceSystem, .MinX = Minimum.X,
			                          .MinY = Minimum.Y, .MaxX = Maximum.X, .MaxY = Maximum.Y
		                          };
}

