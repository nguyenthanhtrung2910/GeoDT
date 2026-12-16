#include "Wall.h"
#include "WallComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SplineComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "UDynamicMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWallCornerAssetTest, "GeoSim.Buildings.Wall.CornerAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWallCornerAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;
	UStaticMesh* Asset{LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Walls/StaticMeshes/ukjsdbjdw_LOD0_TIER2_003.ukjsdbjdw_LOD0_TIER2_003"))};
	if (!TestNotNull(TEXT("Corner source asset"), Asset)) return false;
	const FMeshDescription* Description{Asset->GetMeshDescription(0)};
	if (!TestNotNull(TEXT("Corner source geometry"), Description)) return false;
	FDynamicMesh3 Original{};
	FMeshDescriptionToDynamicMesh Converter{};
	Converter.Convert(Description, Original);
	const FAxisAlignedBox3d SourceBounds{Original.GetBounds()};
	const bool bSourceDirty{Asset->GetOutermost()->IsDirty()};
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	AWall* Wall{World->SpawnActor<AWall>()};
	Wall->WallComponent->WallMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Wall->WallComponent->CornerMesh = Asset;
	Wall->WallComponent->WallHeightCm = 300.0;
	Wall->Spline->ClearSplinePoints(false);
	Wall->Spline->AddSplinePoint(FVector{-1000, 0, 0}, ESplineCoordinateSpace::Local, false);
	Wall->Spline->AddSplinePoint(FVector::ZeroVector, ESplineCoordinateSpace::Local, false);
	Wall->Spline->AddSplinePoint(FVector{0, 1000, 0}, ESplineCoordinateSpace::Local, false);
	Wall->Spline->SetClosedLoop(false);
	for (double Angle : {45.0, 90.0, -90.0, 120.0})
	{
		const FVector Out{FMath::Cos(FMath::DegreesToRadians(Angle)), FMath::Sin(FMath::DegreesToRadians(Angle)), 0.0};
		Wall->Spline->SetLocationAtSplinePoint(2, Out * 1000.0, ESplineCoordinateSpace::Local);
		Wall->GenerateWall();
		if (!TestEqual(*Wall->WallComponent->Status, Wall->WallComponent->DeformedCornerComponents.Num(), 1)) return false;
		TestEqual(TEXT("Deform mode has no duplicate rigid corner"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 0);
		UDynamicMeshComponent* Component{Wall->WallComponent->DeformedCornerComponents[0]};
		TestTrue(TEXT("Deformed geometry uses unit component scale"), Component->GetRelativeScale3D().Equals(FVector::OneVector));
		Component->GetDynamicMesh()->ProcessMesh([&](const FDynamicMesh3& Mesh)
		{
			TestTrue(TEXT("Folded mesh remains valid"), Mesh.CheckValidity(FDynamicMesh3::FValidityOptions{}, EValidityCheckFailMode::ReturnOnly));
			TestTrue(TEXT("Fold plane splits source triangles"), Mesh.VertexCount() > Original.VertexCount());
			TestTrue(TEXT("Source UVs retained"), Mesh.HasAttributes() && Mesh.Attributes()->PrimaryUV() && Mesh.Attributes()->PrimaryUV()->ElementCount() > 0);
			TestTrue(TEXT("Source material assignments retained"), Mesh.Attributes()->HasMaterialID());
			const FAxisAlignedBox3d Bounds{Mesh.GetBounds()};
			TestTrue(TEXT("Target height applied to generated geometry"), FMath::IsNearlyEqual(Bounds.Max.Z - Bounds.Min.Z, 300.0, 0.001));
			for (int32 Vertex : Mesh.VertexIndicesItr()) TestFalse(TEXT("Finite deformed positions"), FVector{Mesh.GetVertex(Vertex)}.ContainsNaN());
			// Original endpoint vertices must remain in planes perpendicular to their respective wall arms.
			double IncomingLength{};
			double OutgoingLength{};
			for (int32 Vertex : Original.VertexIndicesItr())
			{
				const FVector P{Original.GetVertex(Vertex)};
				const FVector Result{Mesh.GetVertex(Vertex)};
				const double Y{P.Y - SourceBounds.Center().Y};
				if (FMath::IsNearlyEqual(P.X, SourceBounds.Min.X, 0.0001))
				{
					TestTrue(TEXT("Incoming endpoint aligns with incoming wall thickness"), FMath::IsNearlyEqual(Result.Y, Y, 0.001));
					IncomingLength = -Result.X;
				}
				if (FMath::IsNearlyEqual(P.X, SourceBounds.Max.X, 0.0001))
				{
					TestTrue(TEXT("Outgoing endpoint aligns with outgoing wall thickness"), FMath::IsNearlyEqual(FVector::DotProduct(Result, FVector{-Out.Y, Out.X, 0.0}), Y, 0.001));
					OutgoingLength = FVector::DotProduct(Result, Out);
				}
			}
			double IncomingPanelEnd{-TNumericLimits<double>::Max()};
			double OutgoingPanelStart{TNumericLimits<double>::Max()};
			for (int32 Index = 0; Index < Wall->WallComponent->WallInstances->GetInstanceCount(); ++Index)
			{
				FTransform Panel{};
				Wall->WallComponent->WallInstances->GetInstanceTransform(Index, Panel);
				if (Panel.GetRotation().GetForwardVector().Equals(FVector::ForwardVector))
					IncomingPanelEnd = FMath::Max(IncomingPanelEnd, Panel.GetLocation().X + 50.0);
				else
					OutgoingPanelStart = FMath::Min(OutgoingPanelStart, FVector::DotProduct(Panel.GetLocation(), Out) - 50.0);
			}
			TestTrue(TEXT("Incoming wing joins last panel without gap"), FMath::IsNearlyEqual(-IncomingLength, IncomingPanelEnd, 0.001));
			TestTrue(TEXT("Outgoing wing joins first panel without gap"), FMath::IsNearlyEqual(OutgoingLength, OutgoingPanelStart, 0.001));
		});
		for (int32 Slot = 0; Slot < Asset->GetStaticMaterials().Num(); ++Slot)
			TestTrue(TEXT("Source material instances reused"), Component->GetMaterial(Slot) == Asset->GetMaterial(Slot));
	}
	Wall->GenerateWall();
	TArray<UDynamicMeshComponent*> Components{};
	Wall->GetComponents(Components);
	TestEqual(TEXT("Regeneration replaces generated corner components"), Components.Num(), 1);
	Wall->WallComponent->bReverseSplineDirection = !Wall->WallComponent->bReverseSplineDirection;
	Wall->GenerateWall();
	TestEqual(TEXT("Reverse regenerates a deformed corner"), Wall->WallComponent->DeformedCornerComponents.Num(), 1);
	Wall->WallComponent->bDeformCornerMesh = false;
	Wall->GenerateWall();
	TestTrue(TEXT("Rigid mode clears dynamic corner copies"), Wall->WallComponent->DeformedCornerComponents.IsEmpty());
	TestEqual(TEXT("Rigid mode restored"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 1);
	FDynamicMesh3 After{};
	Converter.Convert(Asset->GetMeshDescription(0), After);
	TestEqual(TEXT("Source vertex count unchanged"), After.VertexCount(), Original.VertexCount());
	TestEqual(TEXT("Source triangle count unchanged"), After.TriangleCount(), Original.TriangleCount());
	for (int32 Vertex : Original.VertexIndicesItr())
		TestTrue(TEXT("Source asset vertices unchanged"), Original.GetVertex(Vertex).Equals(After.GetVertex(Vertex), 0.0));
	TestEqual(TEXT("Source package dirty state unchanged"), Asset->GetOutermost()->IsDirty(), bSourceDirty);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWallTest, "GeoSim.Buildings.Wall.RigidPanels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWallFloorsTest, "GeoSim.Buildings.Wall.StackedFloors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWallVariantsTest, "GeoSim.Buildings.Wall.RandomVariants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWallVariantsTest::RunTest(const FString& Parameters)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	UStaticMesh* Cube{LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))};
	if (!TestNotNull(TEXT("Variant fixture mesh"), Cube)) return false;
	UStaticMesh* Variant{DuplicateObject<UStaticMesh>(Cube, GetTransientPackage())};
	Variant->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{100, 50, 20}, FVector{300, 70, 220}}});
	AWall* Wall{World->SpawnActor<AWall>()};
	Wall->Spline->ClearSplinePoints(false);
	Wall->Spline->AddSplinePoint(FVector::ZeroVector, ESplineCoordinateSpace::Local, false);
	Wall->Spline->AddSplinePoint(FVector{1000, 0, 0}, ESplineCoordinateSpace::Local, false);
	Wall->Spline->SetSplinePointType(0, ESplinePointType::Linear, false);
	Wall->Spline->SetSplinePointType(1, ESplinePointType::Linear, false);
	Wall->Spline->SetClosedLoop(false);
	UWallGenerationPreset* Preset{NewObject<UWallGenerationPreset>(Wall)};
	Preset->Settings.WallMeshes = {Cube, Variant};
	Preset->Settings.WallMeshRandomSeed = 42;
	Preset->Settings.WallHeightCm = 300.0;
	Preset->Settings.NumFloors = 2;
	Wall->WallComponent->Preset = Preset;
	Wall->GenerateWall();
	UWallComponent* Component{Wall->WallComponent};
	if (!TestTrue(*Component->Status, Component->bGenerationSucceeded)
		|| !TestEqual(TEXT("One additional mesh group"), Component->WallVariantInstances.Num(), 1)) return false;
	const int32 OriginalCount{Component->WallInstances->GetInstanceCount()};
	TestTrue(TEXT("Main mesh and variant are both selected"), OriginalCount > 0 && OriginalCount < 20);
	TestEqual(TEXT("Variants preserve total panel count across floors"),
		OriginalCount + Component->WallVariantInstances[0]->GetInstanceCount(), 20);
	TArray<FTransform> Before{};
	for (int32 Index = 0; Index < Component->WallVariantInstances[0]->GetInstanceCount(); ++Index)
	{
		FTransform Placement{};
		Component->WallVariantInstances[0]->GetInstanceTransform(Index, Placement);
		Before.Add(Placement);
		const FBox Bounds{Variant->GetBoundingBox().TransformBy(Placement)};
		TestTrue(TEXT("Variant retains main panel length"), FMath::IsNearlyEqual(Bounds.GetSize().X, 100.0));
		TestTrue(TEXT("Variant retains configured floor height"), FMath::IsNearlyEqual(Bounds.GetSize().Z, 300.0));
		TestTrue(TEXT("Variant origin is corrected to the spline"), FMath::IsNearlyZero(Bounds.GetCenter().Y));
		TestTrue(TEXT("Variant sits on one of the floor bases"), FMath::IsNearlyZero(Bounds.Min.Z) || FMath::IsNearlyEqual(Bounds.Min.Z, 300.0));
	}
	Wall->GenerateWall();
	TestEqual(TEXT("Seed repeats primary selection"), Component->WallInstances->GetInstanceCount(), OriginalCount);
	if (!TestEqual(TEXT("Seed repeats variant selection"), Component->WallVariantInstances[0]->GetInstanceCount(), Before.Num())) return false;
	for (int32 Index = 0; Index < Before.Num(); ++Index)
	{
		FTransform After{};
		Component->WallVariantInstances[0]->GetInstanceTransform(Index, After);
		TestTrue(TEXT("Seed repeats exact placements"), Before[Index].Equals(After));
	}
	Preset->Settings.WallMeshes.SetNum(1);
	Wall->GenerateWall();
	TestTrue(TEXT("Clearing variants removes generated groups"), Component->WallVariantInstances.IsEmpty());
	TestEqual(TEXT("Without variants all panels use main mesh"), Component->WallInstances->GetInstanceCount(), 20);
	return true;
}

bool FWallFloorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	UStaticMesh* Cube{LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))};
	if (!TestNotNull(TEXT("Floor fixture mesh"), Cube)) return false;
	UStaticMesh* Filler{DuplicateObject<UStaticMesh>(Cube, GetTransientPackage())};
	UStaticMesh* Post{DuplicateObject<UStaticMesh>(Cube, GetTransientPackage())};
	UStaticMesh* Corner{DuplicateObject<UStaticMesh>(Cube, GetTransientPackage())};
	Filler->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-25, -5, -50}, FVector{25, 5, 50}}});
	Post->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-10, -5, -50}, FVector{10, 5, 50}}});
	Corner->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-20, -20, -50}, FVector{20, 20, 50}}});
	AWall* Wall{World->SpawnActor<AWall>()};
	Wall->WallComponent->WallMesh = Cube;
	Wall->WallComponent->WallLengthCm = 400.0;
	Wall->WallComponent->WallHeightCm = 300.0;
	Wall->WallComponent->PostMesh = Post;
	Wall->WallComponent->CornerMesh = Corner;
	Wall->WallComponent->bDeformCornerMesh = false;
	Wall->WallComponent->CornerYawOffsetDegrees = 45.0;
	Wall->WallComponent->FillerMeshes = {Filler};
	Wall->GenerateWall();
	if (!TestEqual(TEXT("Floor fixture has fillers"), Wall->WallComponent->FillerInstances.Num(), 1)) return false;
	auto ReadInstances = [](const UInstancedStaticMeshComponent* Component)
	{
		TArray<FTransform> Transforms{};
		for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
		{
			FTransform Transform{};
			Component->GetInstanceTransform(Index, Transform);
			Transforms.Add(Transform);
		}
		return Transforms;
	};
	const TArray<FTransform> Panels{ReadInstances(Wall->WallComponent->WallInstances)};
	const TArray<FTransform> Posts{ReadInstances(Wall->WallComponent->PostInstances)};
	const TArray<FTransform> Corners{ReadInstances(Wall->WallComponent->CornerInstances)};
	const TArray<FTransform> Fillers{ReadInstances(Wall->WallComponent->FillerInstances[0])};
	Wall->WallComponent->NumFloors = 3;
	Wall->GenerateWall();
	auto CheckStack = [&](const UInstancedStaticMeshComponent* Component, const TArray<FTransform>& Base, double Spacing)
	{
		if (!TestEqual(TEXT("All floor instances present"), Component->GetInstanceCount(), Base.Num() * Wall->WallComponent->NumFloors)) return;
		for (int32 Floor = 0; Floor < Wall->WallComponent->NumFloors; ++Floor)
			for (int32 Index = 0; Index < Base.Num(); ++Index)
			{
				FTransform Transform{};
				Component->GetInstanceTransform(Floor * Base.Num() + Index, Transform);
				TestTrue(TEXT("Floor translated only along Z"), Transform.GetLocation().Equals(Base[Index].GetLocation() + FVector{0, 0, Floor * Spacing}, 0.001));
				TestTrue(TEXT("Stack preserves mesh scale"), Transform.GetScale3D().Equals(Base[Index].GetScale3D()));
				TestTrue(TEXT("Stack preserves mesh rotation"), Transform.GetRotation().Equals(Base[Index].GetRotation()));
			}
	};
	CheckStack(Wall->WallComponent->WallInstances, Panels, 300.0);
	CheckStack(Wall->WallComponent->PostInstances, Posts, 300.0);
	CheckStack(Wall->WallComponent->CornerInstances, Corners, 300.0);
	if (!TestEqual(TEXT("Filler stacking reuses one ISM"), Wall->WallComponent->FillerInstances.Num(), 1)) return false;
	CheckStack(Wall->WallComponent->FillerInstances[0], Fillers, 300.0);
	Wall->WallComponent->NumFloors = 1;
	Wall->GenerateWall();
	TestEqual(TEXT("Reducing floor count removes upper panels"), Wall->WallComponent->WallInstances->GetInstanceCount(), Panels.Num());
	TestEqual(TEXT("Reducing floor count removes upper corners"), Wall->WallComponent->CornerInstances->GetInstanceCount(), Corners.Num());
	Wall->WallComponent->WallHeightCm = 0.0;
	Wall->GenerateWall();
	const TArray<FTransform> NativePanels{ReadInstances(Wall->WallComponent->WallInstances)};
	Wall->WallComponent->NumFloors = 2;
	Wall->GenerateWall();
	CheckStack(Wall->WallComponent->WallInstances, NativePanels, Cube->GetBoundingBox().GetSize().Z);
	Wall->WallComponent->NumFloors = 1;
	Wall->WallComponent->WallHeightCm = 300.0;
	Wall->WallComponent->bDeformCornerMesh = true;
	Wall->GenerateWall();
	const int32 BaseCorners{Wall->WallComponent->DeformedCornerComponents.Num()};
	if (!TestEqual(*Wall->WallComponent->Status, BaseCorners, 4)) return false;
	TArray<FTransform> CornerTransforms{};
	TArray<FDynamicMesh3> CornerMeshes{};
	for (UDynamicMeshComponent* Component : Wall->WallComponent->DeformedCornerComponents)
	{
		CornerTransforms.Add(Component->GetRelativeTransform());
		Component->GetDynamicMesh()->ProcessMesh([&](const FDynamicMesh3& Mesh) { CornerMeshes.Emplace(Mesh); });
	}
	Wall->WallComponent->NumFloors = 3;
	Wall->GenerateWall();
	if (!TestEqual(TEXT("One deformed copy per corner per floor"), Wall->WallComponent->DeformedCornerComponents.Num(), BaseCorners * 3)) return false;
	for (int32 Index = 0; Index < BaseCorners; ++Index)
		for (int32 Floor = 0; Floor < 3; ++Floor)
		{
			UDynamicMeshComponent* Component{Wall->WallComponent->DeformedCornerComponents[Index * 3 + Floor]};
			TestTrue(TEXT("Deformed corner floors offset in Z"), Component->GetRelativeLocation().Equals(CornerTransforms[Index].GetLocation() + FVector{0, 0, Floor * 300.0}, 0.001));
			Component->GetDynamicMesh()->ProcessMesh([&](const FDynamicMesh3& Mesh)
			{
				for (int32 Vertex : Mesh.VertexIndicesItr())
					TestTrue(TEXT("Stacking copies deformed geometry without another deformation"), Mesh.GetVertex(Vertex).Equals(CornerMeshes[Index].GetVertex(Vertex), 1.e-8));
			});
		}
	Wall->WallComponent->NumFloors = 1;
	Wall->GenerateWall();
	TArray<UDynamicMeshComponent*> Components{};
	Wall->GetComponents(Components);
	TestEqual(TEXT("No stale deformed floors after reducing count"), Components.Num(), BaseCorners + 2);
	TestEqual(TEXT("Floor stacking preserves source spline point count"), Wall->Spline->GetNumberOfSplinePoints(), 8);
	TestTrue(TEXT("Floor stacking preserves source spline height"), FMath::IsNearlyZero(Wall->Spline->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::Local).Z));
	Wall->WallComponent->NumFloors = 0;
	Wall->GenerateWall();
	TestEqual(TEXT("Invalid floor count does not publish geometry"), Wall->WallComponent->WallInstances->GetInstanceCount(), 0);
	TestTrue(TEXT("Invalid floor count reports status"), Wall->WallComponent->Status.Contains(TEXT("Num Floors")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWallCornerGroupingTest, "GeoSim.Buildings.Wall.CornerGrouping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWallCornerGroupingTest::RunTest(const FString& Parameters)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	AWall* Wall{World->SpawnActor<AWall>()};
	Wall->WallComponent->WallMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Wall->WallComponent->CornerMesh = Wall->WallComponent->WallMesh;
	Wall->WallComponent->bDeformCornerMesh = false;
	auto SetPoints = [&](const TArray<FVector>& Points, bool bClosed)
	{
		Wall->Spline->ClearSplinePoints(false);
		for (const FVector& Point : Points) Wall->Spline->AddSplinePoint(Point, ESplineCoordinateSpace::Local, false);
		for (int32 Index = 0; Index < Points.Num(); ++Index) Wall->Spline->SetSplinePointType(Index, ESplinePointType::Linear, false);
		Wall->Spline->SetClosedLoop(bClosed, true);
	};
	const TArray<FVector> Rounded{
		FVector{-1000, 0, 10}, FVector{-20, 0, 20}, FVector{-5, 5, 20}, FVector{0, 20, 20}, FVector{0, 1000, 30}
	};
	SetPoints(Rounded, false);
	Wall->Spline->SetSplinePointType(2, ESplinePointType::Curve);
	TArray<FVector> Tangents{};
	for (int32 Index = 0; Index < Rounded.Num(); ++Index)
		Tangents.Add(Wall->Spline->GetTangentAtSplinePoint(Index, ESplineCoordinateSpace::Local));
	Wall->GenerateWall();
	TestEqual(TEXT("Zero merge distance preserves individual bends"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 3);
	Wall->WallComponent->CornerMergeDistanceCm = 50.0;
	Wall->GenerateWall();
	TestEqual(TEXT("Nearby monotone bends become one corner"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 1);
	TestEqual(TEXT("Grouped corner connects two straight runs"), Wall->WallComponent->RunCount, 2);
	FTransform Corner{};
	if (!TestTrue(TEXT("Grouped corner transform available"), Wall->WallComponent->CornerInstances->GetInstanceTransform(0, Corner))) return false;
	const FBox Bounds{Wall->WallComponent->CornerMesh->GetBoundingBox()};
	const FVector Anchor{Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z};
	TestTrue(TEXT("Virtual corner intersects the external arms and averages their height"), Corner.TransformPosition(Anchor).Equals(FVector{0, 0, 20}, 0.001));
	Wall->GenerateWall();
	TestEqual(TEXT("Regeneration replaces grouped corner"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 1);
	TestEqual(TEXT("Grouping preserves original point count"), Wall->Spline->GetNumberOfSplinePoints(), Rounded.Num());
	for (int32 Index = 0; Index < Rounded.Num(); ++Index)
	{
		TestTrue(TEXT("Grouping preserves original point locations"), Wall->Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::Local).Equals(Rounded[Index]));
		TestTrue(TEXT("Grouping preserves original tangents"), Wall->Spline->GetTangentAtSplinePoint(Index, ESplineCoordinateSpace::Local).Equals(Tangents[Index]));
		TestTrue(TEXT("Grouping preserves original point types"), Wall->Spline->GetSplinePointType(Index) == (Index == 2 ? ESplinePointType::Curve : ESplinePointType::Linear));
	}
	Wall->WallComponent->bDeformCornerMesh = true;
	Wall->GenerateWall();
	TestEqual(*Wall->WallComponent->Status, Wall->WallComponent->DeformedCornerComponents.Num(), 1);
	Wall->WallComponent->bDeformCornerMesh = false;
	Wall->WallComponent->CornerMergeDistanceCm = 10.0;
	Wall->GenerateWall();
	TestEqual(TEXT("Bends outside merge distance stay separate"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 3);
	Wall->WallComponent->CornerMergeDistanceCm = 50.0;
	SetPoints({FVector{-1000, 0, 0}, FVector{0, 0, 0}, FVector{10, 5, 0}, FVector{20, 0, 0}, FVector{1000, 0, 0}}, false);
	Wall->GenerateWall();
	TestEqual(TEXT("Opposite turn directions do not merge"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 3);
	SetPoints({FVector{-1000, 0, 0}, FVector{0, 0, 0}, FVector{0, 10, 0}, FVector{-1000, 10, 0}}, false);
	Wall->GenerateWall();
	TestEqual(TEXT("Parallel external arms do not form a distant virtual corner"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 2);
	const TArray<FVector> RoundedLoop{
		FVector{20, 0, 0}, FVector{980, 0, 0}, FVector{995, 5, 0}, FVector{1000, 20, 0},
		FVector{1000, 980, 0}, FVector{995, 995, 0}, FVector{980, 1000, 0}, FVector{20, 1000, 0},
		FVector{5, 995, 0}, FVector{0, 980, 0}, FVector{0, 20, 0}, FVector{5, 5, 0}
	};
	SetPoints(RoundedLoop, true);
	Wall->GenerateWall();
	TestEqual(TEXT("Closed loop merges all four rounded corners including original seam"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 4);
	TestEqual(TEXT("Closed grouped loop has four wall runs"), Wall->WallComponent->RunCount, 4);
	for (int32 Index = 0; Index < RoundedLoop.Num(); ++Index)
		TestTrue(TEXT("Closed grouping preserves source positions"), Wall->Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::Local).Equals(RoundedLoop[Index]));
	Wall->WallComponent->bReverseSplineDirection = !Wall->WallComponent->bReverseSplineDirection;
	Wall->GenerateWall();
	TestEqual(TEXT("Reverse groups the same closed corner regions"), Wall->WallComponent->CornerInstances->GetInstanceCount(), 4);
	TArray<FVector> DenseArc{FVector{-1000, 0, 0}};
	for (int32 Index = 0; Index <= 18; ++Index)
	{
		const double Angle{FMath::DegreesToRadians(-90.0 + Index * 5.0)};
		DenseArc.Add(FVector{200.0 * FMath::Cos(Angle), 200.0 + 200.0 * FMath::Sin(Angle), 0.0});
	}
	DenseArc.Add(FVector{200, 1200, 0});
	SetPoints(DenseArc, false);
	Wall->GenerateWall();
	TestTrue(TEXT("Dense curve cannot chain into a single corner"), Wall->WallComponent->CornerInstances->GetInstanceCount() > 1);
	TestTrue(TEXT("Nearby portions of dense curve still merge"), Wall->WallComponent->CornerInstances->GetInstanceCount() < DenseArc.Num() - 2);
	return true;
}

bool FWallTest::RunTest(const FString& Parameters)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	AWall* Wall{World->SpawnActor<AWall>()};
	TestTrue(TEXT("Closed default square"), Wall->Spline->IsClosedLoop());
	TestEqual(TEXT("Four corners and four midpoints"), Wall->Spline->GetNumberOfSplinePoints(), 8);
	TestTrue(TEXT("Ten meter edges"), FMath::IsNearlyEqual(Wall->Spline->GetSplineLength(), 4000.0f));
	Wall->WallComponent->WallMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Test panel mesh"), Wall->WallComponent->WallMesh.Get())) return false;
	Wall->GenerateWall();
	TestEqual(TEXT("One meter panels cover default perimeter"), Wall->WallComponent->WallInstances->GetInstanceCount(), 40);
	TestEqual(TEXT("Midpoints merge into four runs"), Wall->WallComponent->RunCount, 4);
	for (int32 Index = 0; Index < 40; ++Index)
	{
		FTransform Instance{};
		Wall->WallComponent->WallInstances->GetInstanceTransform(Index, Instance);
		TestTrue(TEXT("Panels are unscaled"), Instance.GetScale3D().Equals(FVector::OneVector));
		TestTrue(TEXT("Bottom aligned to spline"), FMath::IsNearlyEqual(Instance.GetLocation().Z, 50.0));
	}
	Wall->GenerateWall();
	TestEqual(TEXT("Regeneration replaces panels"), Wall->WallComponent->WallInstances->GetInstanceCount(), 40);
	Wall->WallComponent->PostMesh = Wall->WallComponent->WallMesh;
	Wall->GenerateWall();
	TestEqual(TEXT("Post width reduces panels to five per run"), Wall->WallComponent->WallInstances->GetInstanceCount(), 20);
	TestEqual(TEXT("Closed loop posts only at straight panel joins"), Wall->WallComponent->PostInstances->GetInstanceCount(), 16);
	for (int32 Index = 0; Index < Wall->WallComponent->PostInstances->GetInstanceCount(); ++Index)
	{
		FTransform Post{};
		Wall->WallComponent->PostInstances->GetInstanceTransform(Index, Post);
		TestTrue(TEXT("Posts unscaled"), Post.GetScale3D().Equals(FVector::OneVector));
		TestTrue(TEXT("Posts upright"), Post.GetRotation().GetUpVector().Equals(FVector::UpVector));
		TestTrue(TEXT("Posts bottom aligned"), FMath::IsNearlyEqual(Post.GetLocation().Z, 50.0));
		const FVector Location{Post.GetLocation()};
		const bool bAtCorner{(FMath::IsNearlyEqual(Location.X, 0.0) || FMath::IsNearlyEqual(Location.X, 1000.0))
			&& (FMath::IsNearlyEqual(Location.Y, 0.0) || FMath::IsNearlyEqual(Location.Y, 1000.0))};
		TestFalse(TEXT("No posts at square corners"), bAtCorner);
	}
	Wall->GenerateWall();
	TestEqual(TEXT("Regeneration replaces posts"), Wall->WallComponent->PostInstances->GetInstanceCount(), 16);
	Wall->Spline->SetClosedLoop(false);
	Wall->GenerateWall();
	TestEqual(TEXT("Open spline reserves endpoint and internal post space"), Wall->WallComponent->WallInstances->GetInstanceCount(), 17);
	TestEqual(TEXT("Open loop includes endpoint posts and excludes corners"), Wall->WallComponent->PostInstances->GetInstanceCount(), 15);
	Wall->WallComponent->PostMesh = nullptr;
	// 400 cm runs: two 160 cm main panels leave 80 cm. Two 40 cm fillers fit;
	// greedily placing the 60 cm filler would leave an unnecessary 20 cm gap.
	UStaticMesh* Main{DuplicateObject<UStaticMesh>(Wall->WallComponent->WallMesh, GetTransientPackage())};
	UStaticMesh* Filler60{DuplicateObject<UStaticMesh>(Wall->WallComponent->WallMesh, GetTransientPackage())};
	UStaticMesh* Filler40{DuplicateObject<UStaticMesh>(Wall->WallComponent->WallMesh, GetTransientPackage())};
	Main->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-80, -50, -50}, FVector{80, 50, 50}}});
	Filler60->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-30, -50, -50}, FVector{30, 50, 50}}});
	Filler40->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-20, -50, -50}, FVector{20, 50, 50}}});
	if (!TestTrue(TEXT("Test mesh length"), FMath::IsNearlyEqual(Main->GetBoundingBox().GetSize().X, 160.0))) return false;
	Wall->WallComponent->WallMesh = Main;
	Wall->WallComponent->FillerMeshes = {Filler60, Filler40};
	TArray<FVector> Square{};
	for (int32 Index = 0; Index < 8; ++Index)
		Square.Add(Wall->Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::Local) * 0.4);
	// Start on an edge midpoint to verify run merging across the closed-loop seam.
	for (int32 Index = 0; Index < 8; ++Index)
		Wall->Spline->SetLocationAtSplinePoint(Index, Square[(Index + 1) % 8], ESplineCoordinateSpace::Local, false);
	Wall->Spline->SetClosedLoop(true);
	Wall->GenerateWall();
	TestEqual(TEXT("Closed seam merges correctly"), Wall->WallComponent->RunCount, 4);
	TestEqual(TEXT("Main panels retained"), Wall->WallComponent->WallInstances->GetInstanceCount(), 8);
	if (!TestEqual(TEXT("Only exact-fit filler type used"), Wall->WallComponent->FillerInstances.Num(), 1)) return false;
	TestTrue(TEXT("Non-greedy filler selection"), Wall->WallComponent->FillerInstances[0]->GetStaticMesh() == Filler40);
	TestEqual(TEXT("Two fillers per run"), Wall->WallComponent->FillerInstances[0]->GetInstanceCount(), 8);
	// Each 400 cm run must read: 40 cm filler, two 160 cm panels, 40 cm filler.
	for (int32 Run = 0; Run < 4; ++Run)
	{
		FTransform FirstFiller{};
		FTransform LastFiller{};
		FTransform FirstMain{};
		FTransform LastMain{};
		Wall->WallComponent->FillerInstances[0]->GetInstanceTransform(Run * 2, FirstFiller);
		Wall->WallComponent->FillerInstances[0]->GetInstanceTransform(Run * 2 + 1, LastFiller);
		Wall->WallComponent->WallInstances->GetInstanceTransform(Run * 2, FirstMain);
		Wall->WallComponent->WallInstances->GetInstanceTransform(Run * 2 + 1, LastMain);
		const FVector Direction{FirstMain.GetRotation().GetForwardVector()};
		TestTrue(TEXT("Filler precedes main panels"), FMath::IsNearlyEqual(
			FVector::DotProduct(FirstMain.GetLocation() - FirstFiller.GetLocation(), Direction), 100.0));
		TestTrue(TEXT("Filler follows main panels"), FMath::IsNearlyEqual(
			FVector::DotProduct(LastFiller.GetLocation() - LastMain.GetLocation(), Direction), 100.0));
	}
	for (int32 Index = 0; Index < 8; ++Index)
	{
		FTransform Instance{};
		Wall->WallComponent->FillerInstances[0]->GetInstanceTransform(Index, Instance);
		TestTrue(TEXT("Fillers are unscaled"), Instance.GetScale3D().Equals(FVector::OneVector));
	}
	Wall->GenerateWall();
	TArray<UInstancedStaticMeshComponent*> Components{};
	Wall->GetComponents(Components);
	TestEqual(TEXT("No stale filler components after regeneration"), Components.Num(), 4);
	TestEqual(TEXT("Unassigned post mesh leaves no posts"), Wall->WallComponent->PostInstances->GetInstanceCount(), 0);
	UStaticMesh* Narrow{DuplicateObject<UStaticMesh>(Filler40, GetTransientPackage())};
	Narrow->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-5, -50, -50}, FVector{5, 50, 50}}});
	Wall->WallComponent->FillerMeshes = {Narrow, Filler40};
	Wall->GenerateWall();
	if (!TestEqual(TEXT("Prefer fewer wider panels over repeated narrow strips"), Wall->WallComponent->FillerInstances.Num(), 1)) return false;
	TestTrue(TEXT("Wider filler wins even when listed second"), Wall->WallComponent->FillerInstances[0]->GetStaticMesh() == Filler40);
	TestEqual(TEXT("Minimum filler count for same coverage"), Wall->WallComponent->FillerInstances[0]->GetInstanceCount(), 8);
	// Reproduce decorative asset dimensions: maximum coverage alone chooses only narrow strips.
	Main->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-50.128, -50, -50}, FVector{50.128, 50, 50}}});
	Filler40->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-25.064, -50, -50}, FVector{25.064, 50, 50}}});
	Narrow->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-3.6655, -50, -50}, FVector{3.6655, 50, 50}}});
	for (int32 Index = 0; Index < 8; ++Index)
		Wall->Spline->SetLocationAtSplinePoint(Index, Square[(Index + 1) % 8] * 2.5, ESplineCoordinateSpace::Local, false);
	Wall->WallComponent->FillerMeshes = {Filler40, Narrow};
	Wall->WallComponent->FillerGapToleranceCm = 2.0;
	Wall->GenerateWall();
	TestTrue(TEXT("Small gap tolerance allows wider filler"), Wall->WallComponent->FillerInstances.ContainsByPredicate([&](const auto& Component)
		{ return Component->GetStaticMesh() == Filler40; }));
	Wall->WallComponent->FillerGapToleranceCm = 0.0;
	Wall->GenerateWall();
	TestFalse(TEXT("Zero tolerance strictly maximizes coverage"), Wall->WallComponent->FillerInstances.ContainsByPredicate([&](const auto& Component)
		{ return Component->GetStaticMesh() == Filler40; }));
	Wall->WallComponent->WallMesh = nullptr;
	Wall->GenerateWall();
	TestEqual(TEXT("Removing mesh clears instances"), Wall->WallComponent->WallInstances->GetInstanceCount(), 0);
	TestTrue(TEXT("Removing mesh clears fillers"), Wall->WallComponent->FillerInstances.IsEmpty());
	TestEqual(TEXT("Removing wall mesh clears posts"), Wall->WallComponent->PostInstances->GetInstanceCount(), 0);
	AWall* SizedWall{World->SpawnActor<AWall>()};
	SizedWall->WallComponent->WallMesh = Main;
	SizedWall->WallComponent->FillerMeshes = {Filler40};
	SizedWall->WallComponent->PostMesh = Narrow;
	SizedWall->WallComponent->WallLengthCm = 400.0;
	SizedWall->WallComponent->WallHeightCm = 300.0;
	SizedWall->GenerateWall();
	TestTrue(TEXT("Panel sizing preserves spline length"), FMath::IsNearlyEqual(SizedWall->Spline->GetSplineLength(), 4000.0f));
	TestEqual(TEXT("Two 400 cm main panels per run"), SizedWall->WallComponent->WallInstances->GetInstanceCount(), 8);
	TestTrue(TEXT("Fillers still cover the remainder"), !SizedWall->WallComponent->FillerInstances.IsEmpty());
	TArray<UInstancedStaticMeshComponent*> SizedComponents{SizedWall->WallComponent->WallInstances, SizedWall->WallComponent->PostInstances};
	SizedComponents.Append(SizedWall->WallComponent->FillerInstances);
	for (UInstancedStaticMeshComponent* Component : SizedComponents)
	{
		const FBox Bounds{Component->GetStaticMesh()->GetBoundingBox()};
		for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
		{
			FTransform Instance{};
			Component->GetInstanceTransform(Index, Instance);
			TestTrue(TEXT("Panel filler and post match requested height"), FMath::IsNearlyEqual(Bounds.GetSize().Z * Instance.GetScale3D().Z, 300.0));
			if (Component == SizedWall->WallComponent->WallInstances)
				TestTrue(TEXT("Main panel matches requested length"), FMath::IsNearlyEqual(Bounds.GetSize().X * Instance.GetScale3D().X, 400.0));
			else
				TestTrue(TEXT("Filler and post widths unchanged"), FMath::IsNearlyEqual(Instance.GetScale3D().X, 1.0));
			TestTrue(TEXT("Mesh depth unchanged"), FMath::IsNearlyEqual(Instance.GetScale3D().Y, 1.0));
			TestTrue(TEXT("Height scaling preserves bottom alignment"), FMath::IsNearlyZero(Instance.TransformPosition(FVector{Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z}).Z));
		}
	}
	SizedWall->GenerateWall();
	TestTrue(TEXT("Regeneration preserves spline length"), FMath::IsNearlyEqual(SizedWall->Spline->GetSplineLength(), 4000.0f));
	FTransform OriginalPanel{};
	SizedWall->WallComponent->WallInstances->GetInstanceTransform(0, OriginalPanel);
	const FVector OriginalStart{SizedWall->Spline->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::Local)};
	const FVector OriginalNext{SizedWall->Spline->GetLocationAtSplinePoint(1, ESplineCoordinateSpace::Local)};
	SizedWall->WallComponent->bReverseSplineDirection = !SizedWall->WallComponent->bReverseSplineDirection;
	SizedWall->GenerateWall();
	TestTrue(TEXT("Reverse keeps closed loop"), SizedWall->Spline->IsClosedLoop());
	TestTrue(TEXT("Reverse keeps closed loop start"), SizedWall->Spline->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::Local).Equals(OriginalStart));
	TestTrue(TEXT("Reverse preserves perimeter"), FMath::IsNearlyEqual(SizedWall->Spline->GetSplineLength(), 4000.0f));
	FTransform ReversedPanel{};
	// The last reversed run follows the original first run in the opposite direction.
	SizedWall->WallComponent->WallInstances->GetInstanceTransform(6, ReversedPanel);
	TestTrue(TEXT("Reverse flips mesh facing"), ReversedPanel.GetRotation().GetRightVector().Equals(-OriginalPanel.GetRotation().GetRightVector()));
	SizedWall->WallComponent->bReverseSplineDirection = !SizedWall->WallComponent->bReverseSplineDirection;
	SizedWall->GenerateWall();
	TestTrue(TEXT("Reversing preserves spline point order"), SizedWall->Spline->GetLocationAtSplinePoint(1, ESplineCoordinateSpace::Local).Equals(OriginalNext));
	SizedWall->Spline->SetClosedLoop(false);
	const FVector OpenEnd{SizedWall->Spline->GetLocationAtSplinePoint(7, ESplineCoordinateSpace::Local)};
	SizedWall->WallComponent->bReverseSplineDirection = !SizedWall->WallComponent->bReverseSplineDirection;
	SizedWall->GenerateWall();
	TestFalse(TEXT("Reverse keeps spline open"), SizedWall->Spline->IsClosedLoop());
	TestTrue(TEXT("Open reverse keeps the spline endpoint"), SizedWall->Spline->GetLocationAtSplinePoint(7, ESplineCoordinateSpace::Local).Equals(OpenEnd));
	SizedWall->WallComponent->CornerMesh = SizedWall->WallComponent->PostMesh;
	SizedWall->WallComponent->bDeformCornerMesh = false;
	SizedWall->GenerateWall();
	TestEqual(TEXT("Open spline has three corners and no endpoint corners"), SizedWall->WallComponent->CornerInstances->GetInstanceCount(), 3);
	SizedWall->Spline->SetClosedLoop(true);
	SizedWall->GenerateWall();
	TestEqual(TEXT("Closed spline has four corners, ignoring collinear midpoints"), SizedWall->WallComponent->CornerInstances->GetInstanceCount(), 4);
	const FBox CornerBounds{SizedWall->WallComponent->CornerMesh->GetBoundingBox()};
	const FVector CornerAnchor{CornerBounds.GetCenter().X, CornerBounds.GetCenter().Y, CornerBounds.Min.Z};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FTransform Corner{};
		SizedWall->WallComponent->CornerInstances->GetInstanceTransform(Index, Corner);
		TestTrue(TEXT("Rigid corner matches the target wall height"),
			FMath::IsNearlyEqual(Corner.GetScale3D().Z * CornerBounds.GetSize().Z, SizedWall->WallComponent->WallHeightCm));
		TestTrue(TEXT("Height does not change rigid corner width or depth"),
			FMath::IsNearlyEqual(Corner.GetScale3D().X, 1.0) && FMath::IsNearlyEqual(Corner.GetScale3D().Y, 1.0));
		TestTrue(TEXT("Corners remain upright"), Corner.GetRotation().GetUpVector().Equals(FVector::UpVector));
		const FVector Anchor{Corner.TransformPosition(CornerAnchor)};
		TestTrue(TEXT("Corner bottom-center lies at a square corner"), FMath::IsNearlyZero(Anchor.Z)
			&& (FMath::IsNearlyZero(Anchor.X) || FMath::IsNearlyEqual(Anchor.X, 1000.0))
			&& (FMath::IsNearlyZero(Anchor.Y) || FMath::IsNearlyEqual(Anchor.Y, 1000.0)));
	}
	SizedWall->WallComponent->bReverseSplineDirection = !SizedWall->WallComponent->bReverseSplineDirection;
	SizedWall->GenerateWall();
	TestEqual(TEXT("Reverse regenerates four corners"), SizedWall->WallComponent->CornerInstances->GetInstanceCount(), 4);
	SizedWall->WallComponent->CornerMesh = nullptr;
	SizedWall->GenerateWall();
	TestEqual(TEXT("Removing corner mesh clears corner instances"), SizedWall->WallComponent->CornerInstances->GetInstanceCount(), 0);
	// 1000 cm run: 20 cm corner at each end, two 400 cm main panels,
	// two 50 cm fillers and three 20 cm posts exactly fill the remaining 960 cm.
	UStaticMesh* ReservedPost{DuplicateObject<UStaticMesh>(Narrow, GetTransientPackage())};
	UStaticMesh* ReservedCorner{DuplicateObject<UStaticMesh>(Narrow, GetTransientPackage())};
	UStaticMesh* ReservedFiller{DuplicateObject<UStaticMesh>(Filler40, GetTransientPackage())};
	ReservedPost->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-10, -5, -50}, FVector{10, 5, 50}}});
	ReservedCorner->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-20, -20, -50}, FVector{20, 20, 50}}});
	ReservedFiller->SetExtendedBounds(FBoxSphereBounds{FBox{FVector{-25, -5, -50}, FVector{25, 5, 50}}});
	AWall* ReservedWall{World->SpawnActor<AWall>()};
	ReservedWall->WallComponent->WallMesh = Main;
	ReservedWall->WallComponent->WallLengthCm = 400.0;
	ReservedWall->WallComponent->PostMesh = ReservedPost;
	ReservedWall->WallComponent->CornerMesh = ReservedCorner;
	ReservedWall->WallComponent->bDeformCornerMesh = false;
	ReservedWall->WallComponent->CornerYawOffsetDegrees = 45.0;
	ReservedWall->WallComponent->FillerMeshes = {ReservedFiller};
	ReservedWall->GenerateWall();
	TestEqual(TEXT("Reserved layout main count"), ReservedWall->WallComponent->WallInstances->GetInstanceCount(), 8);
	TestEqual(TEXT("Reserved layout post count"), ReservedWall->WallComponent->PostInstances->GetInstanceCount(), 12);
	if (!TestEqual(TEXT("Reserved layout filler component"), ReservedWall->WallComponent->FillerInstances.Num(), 1)) return false;
	TestEqual(TEXT("Reserved layout fillers on both sides"), ReservedWall->WallComponent->FillerInstances[0]->GetInstanceCount(), 8);
	for (int32 Run = 0; Run < 4; ++Run)
	{
		const FVector Start{ReservedWall->Spline->GetLocationAtSplinePoint(Run * 2, ESplineCoordinateSpace::Local)};
		const FVector End{ReservedWall->Spline->GetLocationAtSplinePoint((Run * 2 + 2) % 8, ESplineCoordinateSpace::Local)};
		const FVector Direction{(End - Start).GetSafeNormal()};
		const double ExpectedFillers[]{45.0, 955.0};
		const double ExpectedPosts[]{80.0, 500.0, 920.0};
		const double ExpectedMain[]{290.0, 710.0};
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FTransform Filler{};
			FTransform Panel{};
			ReservedWall->WallComponent->FillerInstances[0]->GetInstanceTransform(Run * 2 + Index, Filler);
			ReservedWall->WallComponent->WallInstances->GetInstanceTransform(Run * 2 + Index, Panel);
			TestTrue(TEXT("Filler clears corner and adjacent post"), FMath::IsNearlyEqual(FVector::DotProduct(Filler.GetLocation() - Start, Direction), ExpectedFillers[Index], 0.001));
			TestTrue(TEXT("Panel clears both adjacent posts"), FMath::IsNearlyEqual(FVector::DotProduct(Panel.GetLocation() - Start, Direction), ExpectedMain[Index], 0.001));
		}
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FTransform Post{};
			ReservedWall->WallComponent->PostInstances->GetInstanceTransform(Run * 3 + Index, Post);
			TestTrue(TEXT("Post occupies its own gap"), FMath::IsNearlyEqual(FVector::DotProduct(Post.GetLocation() - Start, Direction), ExpectedPosts[Index], 0.001));
		}
	}
	ReservedWall->WallComponent->bReverseSplineDirection = !ReservedWall->WallComponent->bReverseSplineDirection;
	ReservedWall->GenerateWall();
	TestEqual(TEXT("Reverse preserves reserved layout counts"), ReservedWall->WallComponent->PostInstances->GetInstanceCount(), 12);
	return true;
}
#endif
