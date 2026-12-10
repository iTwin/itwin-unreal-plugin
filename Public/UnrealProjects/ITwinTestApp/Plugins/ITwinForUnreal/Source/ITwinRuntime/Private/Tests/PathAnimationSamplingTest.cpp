/*--------------------------------------------------------------------------------------+
|
|     $Source: PathAnimationSamplingTest.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_TESTS
#include <PathAnimation/PathAnimSampling.h>
#include <PathAnimation/BakedAnimKeyFrames.h>
#include <Engine/EngineTypes.h>
#include <Misc/AutomationTest.h>
#include <UObject/Package.h>

BEGIN_DEFINE_SPEC(PathAnimationSamplingSpec, "Bentley.ITwinForUnreal.ITwinRuntime.PathAnimationSampling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(PathAnimationSamplingSpec)

void PathAnimationSamplingSpec::Define()
{
	It("samples uneven custom-tangent segments at uniform distances", [this]()
	{
		USplineComponent* Spline = NewObject<USplineComponent>(GetTransientPackage());
		Spline->ClearSplinePoints(false);
		for (double X : { 0., 100., 10100., 10200. })
			Spline->AddSplinePoint(FVector(X, 0, 0), ESplineCoordinateSpace::Local, false);
		for (int32 i = 0; i < 4; ++i)
			Spline->SetTangentAtSplinePoint(i, FVector(100, 0, 0), ESplineCoordinateSpace::Local, false);
		Spline->UpdateSpline();
		const FSplineCurves Curves = Spline->GetSplineCurves();
		TArray<PathAnimHelpers::FPathSample> Samples;
		const FVector Up = Spline->GetDefaultUpVector(ESplineCoordinateSpace::Local);
		const float Length = PathAnimHelpers::SampleSpline(Curves, Spline->GetComponentTransform(), 50.f, &Up, Samples);
		TestTrue(TEXT("valid length"), Length > 10000.f);
		for (int32 i = 1; i + 1 < Samples.Num(); ++i)
			TestTrue(*FString::Printf(TEXT("spacing at sample %d"), i), FMath::Abs(FVector::Dist(Samples[i-1].Position, Samples[i].Position) - 50.) < 1.);
		// Confirm this fixture exposes the default 10-step table's inversion error.
		const FVector Old = Curves.Position.Eval(Curves.ReparamTable.Eval(150.f));
		TestTrue(TEXT("default table exhibits the regression"), FMath::Abs(Old.X - 150.) > 1.);
		TestTrue(TEXT("custom tangent remains unchanged"), Curves.Position.Points[1].LeaveTangent.Equals(FVector(100, 0, 0)));
		Spline->MarkAsGarbage();
	});

	It("resamples an offset curved lane at uniform distances", [this]()
	{
		USplineComponent* Spline = NewObject<USplineComponent>(GetTransientPackage());
		Spline->ClearSplinePoints(false);
		for (const FVector& Point : { FVector(0, 0, 0), FVector(1000, 0, 0), FVector(2000, 300, 0), FVector(3000, 300, 0) })
			Spline->AddSplinePoint(Point, ESplineCoordinateSpace::Local, false);
		for (int32 i = 0; i < 4; ++i)
			Spline->SetTangentAtSplinePoint(i, FVector(1000, 0, 0), ESplineCoordinateSpace::Local, false);
		Spline->UpdateSpline();
		TArray<PathAnimHelpers::FPathSample> Samples, Frames;
		const float Length = PathAnimHelpers::SampleSpline(Spline->GetSplineCurves(), FTransform::Identity, 10.f, nullptr, Samples);
		const float LaneLength = PathAnimHelpers::ResampleLane(Samples, 10.f, Length, 50.f, 150.f, Frames);
		TestTrue(TEXT("offset lane has frames"), Frames.Num() > 2 && LaneLength > 0.f);
		for (int32 i = 1; i + 1 < Frames.Num(); ++i)
			TestTrue(*FString::Printf(TEXT("offset spacing at frame %d"), i),
				FMath::Abs(FVector::Dist(Frames[i - 1].Position, Frames[i].Position) - 50.) < 1.);
		Spline->MarkAsGarbage();
	});

	It("preserves async lane offsets at zero-tangent endpoints", [this]()
	{
		USplineComponent* Spline = NewObject<USplineComponent>(GetTransientPackage());
		Spline->ClearSplinePoints(false);
		Spline->AddSplinePoint(FVector(0, 0, 0), ESplineCoordinateSpace::Local, false);
		Spline->AddSplinePoint(FVector(1000, 0, 0), ESplineCoordinateSpace::Local, false);
		for (int32 i = 0; i < 2; ++i)
			Spline->SetTangentAtSplinePoint(i, FVector::ZeroVector, ESplineCoordinateSpace::Local, false);
		Spline->UpdateSpline();
		const FSplineCurves& Curves = Spline->GetSplineCurves();
		TestTrue(TEXT("start derivative is zero"), Curves.Position.EvalDerivative(0.f).IsNearlyZero());
		TestTrue(TEXT("end derivative is zero"), Curves.Position.EvalDerivative(1.f).IsNearlyZero());
		const FTransform Transform(FRotator(0, 30, 0), FVector(4, 5, 6), FVector(2, 1, 0.5));
		TArray<PathAnimHelpers::FPathSample> Samples;
		const float Length = PathAnimHelpers::SampleSpline(Curves, Transform, 50.f, nullptr, Samples);
		if (TestTrue(TEXT("samples include both endpoints and interior"), Samples.Num() > 2))
		{
			const FVector ExpectedDirection = Transform.TransformVectorNoScale(FVector::ForwardVector);
			const FVector ExpectedRight = -FVector::CrossProduct(ExpectedDirection, FVector::UpVector).GetSafeNormal();
			for (int32 Index : { 0, 1, Samples.Num() - 1 })
			{
				TestTrue(TEXT("direction is forward"), Samples[Index].Direction.Equals(ExpectedDirection, 0.001));
				TestTrue(TEXT("right uses world up"), Samples[Index].Right.Equals(ExpectedRight, 0.001));
			}
			for (float Offset : { -150.f, 0.f, 150.f })
			{
				TArray<PathAnimHelpers::FPathSample> Frames;
				const float LaneLength = PathAnimHelpers::ResampleLane(Samples, 50.f, Length, 50.f, Offset, Frames);
				if (TestTrue(TEXT("lane has endpoint frames"), Frames.Num() > 1))
				{
					TestTrue(TEXT("start lane offset"), Frames[0].Position.Equals(Samples[0].Position + ExpectedRight * Offset, 0.01));
					TestTrue(TEXT("end lane offset"), Frames.Last().Position.Equals(Samples.Last().Position + ExpectedRight * Offset, 0.01));
					TestEqual(TEXT("straight lane length"), LaneLength, Length, 0.1f);
				}
			}
		}
		Spline->MarkAsGarbage();
	});

	It("preserves async endpoint offsets on a vertical zero-tangent spline", [this]()
	{
		USplineComponent* Spline = NewObject<USplineComponent>(GetTransientPackage());
		Spline->ClearSplinePoints(false);
		Spline->AddSplinePoint(FVector::ZeroVector, ESplineCoordinateSpace::Local, false);
		Spline->AddSplinePoint(FVector(0, 0, 1000), ESplineCoordinateSpace::Local, false);
		for (int32 i = 0; i < 2; ++i)
			Spline->SetTangentAtSplinePoint(i, FVector::ZeroVector, ESplineCoordinateSpace::Local, false);
		Spline->UpdateSpline();
		const FSplineCurves& Curves = Spline->GetSplineCurves();
		TestTrue(TEXT("start derivative is zero"), Curves.Position.EvalDerivative(0.f).IsNearlyZero());
		TestTrue(TEXT("end derivative is zero"), Curves.Position.EvalDerivative(1.f).IsNearlyZero());
		TArray<PathAnimHelpers::FPathSample> Samples;
		const float Length = PathAnimHelpers::SampleSpline(Curves, FTransform::Identity, 50.f, nullptr, Samples);
		if (TestTrue(TEXT("samples include both endpoints and interior"), Samples.Num() > 2))
		{
			const FVector ExpectedRight = -FVector::RightVector;
			for (int32 Index : { 0, Samples.Num() - 1 })
			{
				TestTrue(TEXT("repaired vertical direction"), Samples[Index].Direction.Equals(FVector::UpVector, 0.001));
				TestTrue(TEXT("fallback right is perpendicular"), Samples[Index].Right.Equals(ExpectedRight, 0.001));
			}
			TestTrue(TEXT("ordinary vertical sample is unchanged"), Samples[1].Right.IsNearlyZero());
			for (float Offset : { -150.f, 150.f })
			{
				TArray<PathAnimHelpers::FPathSample> Frames;
				PathAnimHelpers::ResampleLane(Samples, 50.f, Length, 50.f, Offset, Frames);
				if (TestTrue(TEXT("lane has endpoint frames"), Frames.Num() > 1))
				{
					TestTrue(TEXT("start lane offset"), Frames[0].Position.Equals(Samples[0].Position + ExpectedRight * Offset, 0.01));
					TestTrue(TEXT("end lane offset"), Frames.Last().Position.Equals(Samples.Last().Position + ExpectedRight * Offset, 0.01));
				}
			}
		}
		Spline->MarkAsGarbage();
	});

	It("preserves the component right vector for a rotated spline", [this]()
	{
		USplineComponent* Spline = NewObject<USplineComponent>(GetTransientPackage());
		Spline->SetRelativeTransform(FTransform(FRotator(10, 30, 20), FVector(4, 5, 6), FVector(2, 1, 0.5)));
		Spline->SetDefaultUpVector(FVector(0, 0.5, 1).GetSafeNormal(), ESplineCoordinateSpace::Local);
		Spline->SetRotationAtSplinePoint(0, FRotator(0, 0, 35), ESplineCoordinateSpace::Local, true);
		const FVector Up = Spline->GetDefaultUpVector(ESplineCoordinateSpace::Local);
		TArray<PathAnimHelpers::FPathSample> Samples;
		PathAnimHelpers::SampleSpline(Spline->GetSplineCurves(), Spline->GetComponentTransform(), 10.f, &Up, Samples);
		if (TestTrue(TEXT("samples exist"), Samples.Num() > 0))
		{
			TestTrue(TEXT("right vector matches component"), Samples[0].Right.Equals(
				Spline->GetRightVectorAtDistanceAlongSpline(0.f, ESplineCoordinateSpace::World), 0.001));
			TestTrue(TEXT("tangent matches component"), Samples[0].Direction.Equals(
				Spline->GetTangentAtDistanceAlongSpline(0.f, ESplineCoordinateSpace::World).GetSafeNormal(), 0.001));
		}
		Spline->MarkAsGarbage();
	});

	It("reuses the original sampling grid for each lane step", [this]()
	{
		USplineComponent* Spline = NewObject<USplineComponent>(GetTransientPackage());
		Spline->ClearSplinePoints(false);
		for (const FVector& Point : { FVector(0, 0, 0), FVector(600, 180, 20), FVector(1307, 0, 40) })
			Spline->AddSplinePoint(Point, ESplineCoordinateSpace::Local, false);
		Spline->SetRelativeTransform(FTransform(FRotator(10, 30, 20), FVector(4, 5, 6), FVector(2, 1, 0.5)));
		Spline->UpdateSpline();
		TArray<PathAnimHelpers::FSampledSpline> Cache;
		const FVector Up = Spline->GetDefaultUpVector(ESplineCoordinateSpace::Local);
		for (float Offset : { 0.f, 150.f, -75.f, 0.f })
		{
			const float Step = UBakedAnimKeyFrames::GetSamplingStep(true, FMath::Abs(Offset) > KINDA_SMALL_NUMBER);
			TArray<PathAnimHelpers::FPathSample> Fresh, Expected, Actual;
			const float Length = PathAnimHelpers::SampleSpline(Spline->GetSplineCurves(), Spline->GetComponentTransform(), Step, &Up, Fresh);
			const auto& Cached = PathAnimHelpers::GetOrSampleSpline(*Spline, Step, Cache);
			const float ExpectedLength = PathAnimHelpers::ResampleLane(Fresh, Step, Length, 50.f, Offset, Expected);
			const float ActualLength = PathAnimHelpers::ResampleLane(Cached.Samples, Step, Cached.Length, 50.f, Offset, Actual);
			TestEqual(TEXT("lane length matches independent sampling"), ActualLength, ExpectedLength, 0.0001f);
			if (TestEqual(TEXT("frame count matches independent sampling"), Actual.Num(), Expected.Num()))
				for (int32 i = 0; i < Actual.Num(); ++i)
				{
					TestTrue(TEXT("position matches"), Actual[i].Position.Equals(Expected[i].Position, 0.0001));
					TestTrue(TEXT("direction matches"), Actual[i].Direction.Equals(Expected[i].Direction, 0.0001));
					TestTrue(TEXT("right matches"), Actual[i].Right.Equals(Expected[i].Right, 0.0001));
				}
		}
		TestEqual(TEXT("one sample set per distinct step"), Cache.Num(), 2);
		Spline->MarkAsGarbage();
	});

	It("interpolates every offset lane crossing and the final playback interval", [this]()
	{
		TArray<PathAnimHelpers::FPathSample> Samples;
		Samples.Add({ FVector(0, 0, 0), FVector::ForwardVector, FVector::RightVector });
		Samples.Add({ FVector(130, 0, 0), FVector::ForwardVector, FVector::RightVector });
		TArray<PathAnimHelpers::FPathSample> Frames;
		const float Length = PathAnimHelpers::ResampleLane(Samples, 130.f, 130.f, 50.f, 30.f, Frames);
		TestEqual(TEXT("offset lane length"), Length, 130.f, 0.001f);
		if (TestEqual(TEXT("multiple crossings and endpoint"), Frames.Num(), 4))
		{
			for (int32 i = 0; i < 4; ++i)
				TestTrue(TEXT("offset position"), Frames[i].Position.Equals(FVector(i == 3 ? 130 : 50 * i, 30, 0), 0.001));
			UBakedAnimKeyFrames* Baked = NewObject<UBakedAnimKeyFrames>(GetTransientPackage());
			TArray<FTransform> Transforms;
			for (const auto& Frame : Frames)
				Transforms.Emplace(FQuat::Identity, Frame.Position);
			Baked->CopyFromData(0, 10.f, Length, Transforms);
			TestTrue(TEXT("partial last frame uses correct time"), Baked->GetTransform(11.f, true, false).GetLocation().Equals(FVector(110, 30, 0), 0.001));
			TestTrue(TEXT("reverse uses correct time"), Baked->GetTransform(2.f, true, true).GetLocation().Equals(FVector(110, 30, 0), 0.001));
			Baked->MarkAsGarbage();
		}
	});

	It("keeps ground selection and fallback repair after lane resampling", [this]()
	{
		TArray<PathAnimHelpers::FPathSample> Samples = {
			{ FVector(0, 0, 0), FVector::ForwardVector, FVector::RightVector },
			{ FVector(100, 0, 0), FVector::ForwardVector, FVector::RightVector } };
		TArray<FTransform> Frames;
		float Length = 0.f;
		PathAnimHelpers::PrecomputeKeyFrames(nullptr, Samples, 100.f, 100.f, 20.f, Frames, Length);
		if (!TestEqual(TEXT("resampled frames"), Frames.Num(), 3))
			return;
		TestTrue(TEXT("offset preserved"), Frames[1].GetLocation().Equals(FVector(50, 20, 0), 0.001));
		FHitResult RoadHit;
		RoadHit.bBlockingHit = true;
		RoadHit.ImpactPoint = FVector(0, 20, 10);
		RoadHit.ImpactNormal = FVector::UpVector;
		FHitResult SurfaceHit = RoadHit;
		SurfaceHit.ImpactPoint.Z = 30;
		FHitResult Selected;
		if (TestTrue(TEXT("road hit selected"), PathAnimHelpers::SelectRoadHit(
			Frames[0].GetLocation(), { RoadHit }, SurfaceHit, std::nullopt, Selected)))
			TestEqual(TEXT("iModel takes priority"), Selected.ImpactPoint.Z, 10.);
		Frames[0].SetLocation(FVector(0, 20, 10));
		Frames[2].SetLocation(FVector(100, 20, 30));
		TestEqual(TEXT("fallback repaired"), PathAnimHelpers::InterpolateGroundFallbackHeights(
			Frames, { false, true, false }), 1);
		TestEqual(TEXT("interpolated height"), Frames[1].GetLocation().Z, 20.);
	});
}
#endif
