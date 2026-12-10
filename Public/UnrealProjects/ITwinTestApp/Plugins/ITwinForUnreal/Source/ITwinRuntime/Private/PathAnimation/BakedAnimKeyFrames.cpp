/*--------------------------------------------------------------------------------------+
|
|     $Source: BakedAnimKeyFrames.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include <PathAnimation/BakedAnimKeyFrames.h>
#include <PathAnimation/PathAnimSampling.h>
#include <Spline/ITwinSplineHelper.h>
#include <Components/SplineComponent.h>
#include <Math/UEMathConversion.h>
#include <EngineUtils.h> // for TActorIterator<>
#include <HAL/PlatformTime.h>
#include <ITwinIModel.h>
#include <ITwinRealityData.h>
#include <ProfilingDebugging/CpuProfilerTrace.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <BeHeaders/Compil/EnumSwitchCoverage.h>
#	include <Core/Tools/Log.h>
#	include <SDK/Core/Visualization/RefID.h>
#include <Compil/AfterNonUnrealIncludes.h>


float UBakedAnimKeyFrames::BakedFramesStep = 50.f; // 50 cm between the baked frames

namespace PathAnimHelpers
{
bool SelectRoadHit(FVector const& SplinePosition, TArray<FHitResult> const& IModelHits,
	FHitResult const& SurfaceHit, std::optional<double> const& PreviousHeightOffset, FHitResult& OutHit)
{
	constexpr double MaxHeightOffsetChange = 100.;
	OutHit = FHitResult();
	auto IsCompatible = [&](FHitResult const& Hit)
		{
			if (!Hit.bBlockingHit || Hit.ImpactPoint.ContainsNaN())
				return false;
			double const HeightOffset = Hit.ImpactPoint.Z - SplinePosition.Z;
			return !PreviousHeightOffset
					|| FMath::Abs(HeightOffset - *PreviousHeightOffset) <= MaxHeightOffsetChange;
		};
	double BestScore = TNumericLimits<double>::Max();
	for (FHitResult const& Hit : IModelHits)
	{
		if (!IsCompatible(Hit) || Hit.ImpactNormal.ContainsNaN() || Hit.ImpactNormal.Z <= 0.)
			continue;
		double const Score = FMath::Abs(Hit.ImpactPoint.Z - SplinePosition.Z
			- PreviousHeightOffset.value_or(0.));
		if (Score < BestScore)
		{
			BestScore = Score;
			OutHit = Hit;
		}
	}
	if (!OutHit.bBlockingHit && IsCompatible(SurfaceHit))
		OutHit = SurfaceHit;
	return OutHit.bBlockingHit;
}

int32 InterpolateGroundFallbackHeights(TArray<FTransform>& Frames, TArray<bool> const& GroundFallbacks)
{
	if (Frames.Num() != GroundFallbacks.Num())
		return 0;
	int32 RepairedCount = 0;
	int32 PreviousValidIndex = INDEX_NONE;
	for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
	{
		if (GroundFallbacks[FrameIndex])
			continue;
		if (PreviousValidIndex != INDEX_NONE && FrameIndex > PreviousValidIndex + 1)
		{
			double TotalDistance = 0.;
			for (int32 Index = PreviousValidIndex + 1; Index <= FrameIndex; ++Index)
			{
				FVector const Delta = Frames[Index].GetLocation() - Frames[Index - 1].GetLocation();
				TotalDistance += FVector2D(Delta.X, Delta.Y).Size();
			}
			double Distance = 0.;
			double const StartHeight = Frames[PreviousValidIndex].GetLocation().Z;
			double const EndHeight = Frames[FrameIndex].GetLocation().Z;
			for (int32 Index = PreviousValidIndex + 1; Index < FrameIndex; ++Index)
			{
				FVector const Delta = Frames[Index].GetLocation() - Frames[Index - 1].GetLocation();
				Distance += FVector2D(Delta.X, Delta.Y).Size();
				double const Alpha = TotalDistance > 0. ? Distance / TotalDistance
					: static_cast<double>(Index - PreviousValidIndex) / (FrameIndex - PreviousValidIndex);
				FVector Location = Frames[Index].GetLocation();
				Location.Z = FMath::Lerp(StartHeight, EndHeight, Alpha);
				Frames[Index].SetLocation(Location);
				++RepairedCount;
			}
		}
		PreviousValidIndex = FrameIndex;
	}
	return RepairedCount;
}

bool FindHeight(UWorld* World, const FVector& InPos, float& OutHeight, FVector& OutNormal, float maxHeight = 1000)
{
	// Raycast from above to below the point
	FVector Start = InPos + FVector(0, 0, maxHeight); // start high above
	FVector End = InPos - FVector(0, 0, 10000); // cast far below

	FHitResult HitResult;
	FCollisionQueryParams Params(NAME_None, false, nullptr);
	Params.bReturnPhysicalMaterial = false;

	bool bHit = World->LineTraceSingleByChannel(
		HitResult,
		Start,
		End,
		ECC_Visibility, // or create a custom channel if needed
		Params
	);

#if 0//WITH_EDITOR
	// Optional: visualize the trace in editor
	DrawDebugLine(World, Start, End, FColor::Green, false, 2.0f, 0, 1.0f);
	if (bHit)
	{
		DrawDebugPoint(World, HitResult.ImpactPoint, 12.0f, FColor::Red, false, 2.0f);
	}
#endif

	if (bHit)
	{
		// Using GetOwner() because the hit actor is actually the cesium tileset
		AActor* HitTilesetOwner = nullptr;
		if (HitResult.HasValidHitObjectHandle())
			if (AActor* HitTileset = HitResult.GetActor())
				HitTilesetOwner = HitTileset->GetOwner(); // may be null or sth else than an iModel of course
		if (Cast<AITwinIModel>(HitTilesetOwner) || Cast<AITwinRealityData>(HitTilesetOwner))
		{
			OutHeight = HitResult.ImpactPoint.Z;
			OutNormal = HitResult.ImpactNormal.GetSafeNormal();
			return true;
		}
	}

	// Default fallback if nothing was hit
	OutHeight = InPos.Z;
	OutNormal = FVector::UpVector;
	return false;
}

AITwinSplineHelper* FindAnimationSpline(UWorld* World, const AdvViz::SDK::RefID& SplineId)
{
	if (!World)
		return nullptr;
	for (TActorIterator<AITwinSplineHelper> It(World); It; ++It)
	{
		auto splineInst = It->GetAVizSpline()->GetRAutoLock();
		if (splineInst->GetId() == SplineId)
			return *It;
	}
	return nullptr;
}

bool HasCurvedIntervals(const USplineComponent* Spline)
{
	const float DirectionTolerance = 0.9999f;
	// Iterate over all spline points
	for (int32 i = 0; i < Spline->GetNumberOfSplinePoints() - 1; ++i)
	{
		const FVector P0 = Spline->GetLocationAtSplinePoint(i, ESplineCoordinateSpace::Local);
		const FVector P1 = Spline->GetLocationAtSplinePoint(i + 1, ESplineCoordinateSpace::Local);

		const FVector Chord = P1 - P0;
		const float ChordLengthSq = Chord.SizeSquared();

		if (ChordLengthSq < SMALL_NUMBER)
			continue;

		const FVector Direction = Chord.GetSafeNormal();

		const FVector T0 = Spline->GetTangentAtSplinePoint(i, ESplineCoordinateSpace::Local).GetSafeNormal();
		const FVector T1 = Spline->GetTangentAtSplinePoint(i + 1, ESplineCoordinateSpace::Local).GetSafeNormal();

		// Check if tangents point in the same direction as the segment
		if (FVector::DotProduct(T0, Direction) < DirectionTolerance ||
			FVector::DotProduct(T1, Direction) < DirectionTolerance)
		{
			return true;
		}
	}
	return false;
}

bool IsValidSplineLength(float SplineLength)
{
	constexpr float MaxReasonableSplineLength = 2'000'000.0f; // 20 km
	return FMath::IsFinite(SplineLength) && SplineLength >= 1.f && SplineLength <= MaxReasonableSplineLength;
}

bool IsValidSpline(const FSplineCurves& SplineCurves)
{
	return IsValidSplineLength(SplineCurves.GetSplineLength());
}

float SampleSpline(const FSplineCurves& Curves, const FTransform& ComponentToWorld, float SamplingStep,
	const FVector* DefaultUp, TArray<FPathSample>& OutSamples)
{
	OutSamples.Reset();
	if (SamplingStep <= 0.f || Curves.Position.Points.Num() < 2)
		return 0.f;

	// Rebuild only the distance table, preserving all snapshot tangents and loop keys.
	FInterpCurveFloat ReparamTable;
	ReparamTable.bIsLooped = Curves.ReparamTable.bIsLooped;
	ReparamTable.LoopKeyOffset = Curves.ReparamTable.LoopKeyOffset;
	const bool bClosed = Curves.Position.bIsLooped;
	const int32 NumSegments = Curves.Position.Points.Num() - (bClosed ? 0 : 1);
	float Length = 0.f;
	for (int32 Segment = 0; Segment < NumSegments; ++Segment)
	{
		const float SegmentLength = Curves.GetSegmentLength(Segment, 1.f, bClosed, ComponentToWorld.GetScale3D());
		if (!FMath::IsFinite(SegmentLength) || SegmentLength < 0.f || Length + SegmentLength > 2000000.f)
			return 0.f;
		const int32 Steps = FMath::CeilToInt(FMath::Clamp(SegmentLength / 25.f, 10.f, 2000.f));
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			const float Param = static_cast<float>(Step) / Steps;
			const float Partial = Step ? Curves.GetSegmentLength(Segment, Param, bClosed, ComponentToWorld.GetScale3D()) : 0.f;
			ReparamTable.Points.Emplace(Length + Partial, Segment + Param, 0.f, 0.f, CIM_Linear);
		}
		Length += SegmentLength;
	}
	ReparamTable.Points.Emplace(Length, static_cast<float>(NumSegments), 0.f, 0.f, CIM_Linear);
	if (!IsValidSplineLength(Length))
		return 0.f;

	const int32 Count = FMath::CeilToInt(Length / SamplingStep) + 1;
	OutSamples.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float Distance = FMath::Min(Index * SamplingStep, Length);
		const float Key = ReparamTable.Eval(Distance);
		const FVector Derivative = Curves.Position.EvalDerivative(Key);
		const FVector LocalDirection = Derivative.GetSafeNormal();
		FPathSample& Sample = OutSamples.AddDefaulted_GetRef();
		Sample.Position = ComponentToWorld.TransformPosition(Curves.Position.Eval(Key));
		Sample.Direction = (DefaultUp ? ComponentToWorld.TransformVector(Derivative)
			: ComponentToWorld.TransformVectorNoScale(Derivative)).GetSafeNormal();
		if (DefaultUp)
		{
			FQuat Rotation = Curves.Rotation.Eval(Key, FQuat::Identity);
			Rotation.Normalize();
			const FVector Up = Rotation.RotateVector(*DefaultUp);
			const FQuat Frame = FRotationMatrix::MakeFromXZ(LocalDirection, Up).ToQuat();
			Sample.Right = ComponentToWorld.TransformVectorNoScale(Frame.RotateVector(FVector::RightVector));
		}
		else
			Sample.Right = -FVector::CrossProduct(Sample.Direction, FVector::UpVector).GetSafeNormal();
	}
	if (OutSamples.Num() > 1)
	{
		auto RepairEndpoint = [DefaultUp](FPathSample& Endpoint, const FPathSample& Neighbor)
			{
				if (Endpoint.Direction.IsNearlyZero())
				{
					Endpoint.Direction = Neighbor.Direction;
					if (!DefaultUp)
					{
						Endpoint.Right = -FVector::CrossProduct(Endpoint.Direction, FVector::UpVector).GetSafeNormal();
						if (Endpoint.Right.IsNearlyZero())
							Endpoint.Right = -FVector::CrossProduct(Endpoint.Direction, FVector::ForwardVector).GetSafeNormal();
					}
				}
			};
		RepairEndpoint(OutSamples[0], OutSamples[1]);
		RepairEndpoint(OutSamples.Last(), OutSamples[OutSamples.Num() - 2]);
	}
	return Length;
}

const FSampledSpline& GetOrSampleSpline(const USplineComponent& Spline, float SamplingStep,
	TArray<FSampledSpline>& SampleCache)
{
	FSampledSpline* Sampled = SampleCache.FindByPredicate(
		[SamplingStep](const FSampledSpline& Entry) { return Entry.SamplingStep == SamplingStep; });
	if (!Sampled)
	{
		Sampled = &SampleCache.AddDefaulted_GetRef();
		Sampled->SamplingStep = SamplingStep;
		const FVector DefaultUp = Spline.GetDefaultUpVector(ESplineCoordinateSpace::Local);
		Sampled->Length = SampleSpline(Spline.GetSplineCurves(), Spline.GetComponentTransform(),
			SamplingStep, &DefaultUp, Sampled->Samples);
	}
	return *Sampled;
}

float ResampleLane(const TArray<FPathSample>& Samples, float SamplingStep, float SplineLength,
	float FrameStep, float Offset, TArray<FPathSample>& OutFrames)
{
	OutFrames.Reset();
	if (Samples.IsEmpty() || SamplingStep <= 0.f || FrameStep <= 0.f)
		return 0.f;
	const bool bOffset = FMath::Abs(Offset) > KINDA_SMALL_NUMBER;
	auto LaneSample = [Offset, bOffset](FPathSample Sample)
		{
			if (bOffset)
				Sample.Position += Sample.Right * Offset;
			return Sample;
		};
	FPathSample Prev = LaneSample(Samples[0]);
	OutFrames.Add(Prev);
	double Accumulated = 0.0;
	double NextFrame = FrameStep;
	for (int32 i = 1; i < Samples.Num(); ++i)
	{
		const FPathSample Current = LaneSample(Samples[i]);
		const double Segment = bOffset ? FVector::Dist(Prev.Position, Current.Position)
			: FMath::Min(static_cast<double>(i) * SamplingStep, static_cast<double>(SplineLength)) - Accumulated;
		const double End = Accumulated + Segment;
		while (Segment > 0.0 && NextFrame <= End)
		{
			const double Alpha = FMath::Clamp((NextFrame - Accumulated) / Segment, 0.0, 1.0);
			OutFrames.Add({ FMath::Lerp(Prev.Position, Current.Position, Alpha),
				FMath::Lerp(Prev.Direction, Current.Direction, Alpha).GetSafeNormal(),
				FMath::Lerp(Prev.Right, Current.Right, Alpha).GetSafeNormal() });
			NextFrame += FrameStep;
		}
		Accumulated = End;
		Prev = Current;
	}
	// Include the final partial interval; playback handles its actual duration.
	if (Accumulated > 0.0 && NextFrame - FrameStep < Accumulated - 1.e-4)
		OutFrames.Add(Prev);
	return static_cast<float>(Accumulated);
}

void PrecomputeKeyFrames(UWorld* World, const TArray<FPathSample>& Samples, float SamplingStep,
	float SplineLength, float Offset, TArray<FTransform>& OutTransforms, float& OutTotalLength)
{
	TArray<FPathSample> Frames;
	OutTotalLength = ResampleLane(Samples, SamplingStep, SplineLength,
		UBakedAnimKeyFrames::GetBakedFramesStep(), Offset, Frames);
	OutTransforms.Reset(Frames.Num());
	const FQuat AlignmentFix(FVector::UpVector, 3 * PI / 2);
	for (const FPathSample& Frame : Frames)
	{
		FVector SplineLocation = Frame.Position;
		float GroundZ = 0.f;
		FVector GroundNormal = FVector::UpVector;
		// Async baking passes no world: precise ground queries run later on the game thread.
		if (World && FindHeight(World, SplineLocation, GroundZ, GroundNormal, 200))
			SplineLocation.Z = GroundZ;
		const FVector Right = FVector::CrossProduct(GroundNormal, Frame.Direction).GetSafeNormal();
		const FVector AlignedForward = FVector::CrossProduct(Right, GroundNormal).GetSafeNormal();
		const FMatrix Basis(AlignedForward, Right, GroundNormal, FVector::ZeroVector);
		OutTransforms.Emplace(FQuat(Basis) * AlignmentFix, SplineLocation);
	}
}

} // namespace PathAnimHelpers

void UBakedAnimKeyFrames::CopyFromData(int32 InLaneIdx, float InSpeed, float InTotalLength, const TArray<FTransform>& InTransforms)
{
	LaneIdx = InLaneIdx;
	TotalLength = InTotalLength;
	TotalTime = InSpeed > 0.f ? InTotalLength / InSpeed : 0.f;
	Transforms = InTransforms;
	Status = Transforms.Num() > 1 && TotalTime > 0.f ? EBakedKeyFramesStatus::Ready : EBakedKeyFramesStatus::Invalid;
}

void UBakedAnimKeyFrames::MarkForUpdate()
{
	Status = EBakedKeyFramesStatus::NeedsUpdate;
}

bool UBakedAnimKeyFrames::NeedsUpdate() const
{
	return Status == EBakedKeyFramesStatus::NeedsUpdate || Status == EBakedKeyFramesStatus::Invalid;
}

bool UBakedAnimKeyFrames::IsReady() const
{
	return Status == EBakedKeyFramesStatus::Ready && Transforms.Num() > 0;
}

float UBakedAnimKeyFrames::GetTotalTime() const
{
	return TotalTime;
}

float UBakedAnimKeyFrames::GetTotalLength() const
{
	return TotalLength;
}

int32 UBakedAnimKeyFrames::GetLaneIndex() const
{
	return LaneIdx;
}

void UBakedAnimKeyFrames::SetSpeed(float InSpeed)
{
	if (InSpeed > 0.f)
		TotalTime = TotalLength / InSpeed;
}

void UBakedAnimKeyFrames::BakeSpline(UWorld* World, const AdvViz::SDK::RefID& SplineId, float InSpeed, int32 InLaneIdx, float InOffset)
{
	const double BakeStartTime = FPlatformTime::Seconds();
	AITwinSplineHelper* AnimSpline = PathAnimHelpers::FindAnimationSpline(World, SplineId);
	USplineComponent* UESpline = AnimSpline ? AnimSpline->GetSplineComponent() : nullptr;
	TArray<PathAnimHelpers::FSampledSpline> SampleCache;
	BakeSpline(World, AnimSpline, UESpline, InSpeed, InLaneIdx, InOffset, SampleCache);
	BE_LOGI("App", "BakeSpline benchmark (standalone, including lookup and sampling): "
		<< (FPlatformTime::Seconds() - BakeStartTime) * 1000.0 << " ms");
}

void UBakedAnimKeyFrames::BakeSpline(UWorld* World, AITwinSplineHelper* AnimSpline, USplineComponent* UESpline, float InSpeed,
	int32 InLaneIdx, float InOffset, TArray<PathAnimHelpers::FSampledSpline>& SampleCache)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BakedAnimKeyFrames_BakeSpline);
	const double BakeStartTime = FPlatformTime::Seconds();
	auto LogBakeDuration = [BakeStartTime](const char* Outcome)
		{
			const double ElapsedMs = (FPlatformTime::Seconds() - BakeStartTime) * 1000.0;
			BE_LOGI("App", "BakeSpline benchmark (" << Outcome << "): " << ElapsedMs << " ms");
		};

	Status = EBakedKeyFramesStatus::InProgress;
	Transforms.Empty();

	if (!World || !AnimSpline || InSpeed <= 0.0f)
	{
		Status = EBakedKeyFramesStatus::Invalid;
		LogBakeDuration("invalid input");
		return;
	}

	if (!UESpline)
	{
		Status = EBakedKeyFramesStatus::Invalid;
		LogBakeDuration("missing spline component");
		return;
	}

	LaneIdx = InLaneIdx;

	TotalLength = UESpline->GetSplineLength(); // in cm
	BE_LOGI("App", "Processing animation spline of length " << TotalLength);
	if (!PathAnimHelpers::IsValidSplineLength(TotalLength))
	{
		BE_LOGI("App", "Invalid spline, animation baking cancelled");
		Status = EBakedKeyFramesStatus::Invalid;
		LogBakeDuration("invalid spline length");
		return;
	}


	const bool bOffset = FMath::Abs(InOffset) > KINDA_SMALL_NUMBER;
	const float DistanceStep = GetSamplingStep(PathAnimHelpers::HasCurvedIntervals(UESpline), bOffset);
	const PathAnimHelpers::FSampledSpline& Sampled = PathAnimHelpers::GetOrSampleSpline(*UESpline, DistanceStep, SampleCache);
	PathAnimHelpers::PrecomputeKeyFrames(World, Sampled.Samples, DistanceStep, Sampled.Length, InOffset, Transforms, TotalLength);
	BE_LOGI("App", "Successfully baked " << Transforms.Num() << " keyframes for lane " << LaneIdx << ", final lane length is " << 0.01 * TotalLength << "m");
	TotalTime = TotalLength / InSpeed;

	Status = Transforms.Num() > 1 && TotalTime > 0.f ? EBakedKeyFramesStatus::Ready : EBakedKeyFramesStatus::Invalid;
	LogBakeDuration(Status == EBakedKeyFramesStatus::Ready ? "ready" : "invalid (no keyframes)");
}

int32 UBakedAnimKeyFrames::GetKeyframeIndex(float Time)
{
	if (!IsReady())
		return -1;

	int32 Index = FMath::FloorToInt(FMath::Clamp(Time / TotalTime, 0.f, 1.f) * TotalLength / BakedFramesStep);
	return FMath::Clamp(Index, 0, Transforms.Num() - 2); // -2 to allow interpolation with next frame
}

FTransform UBakedAnimKeyFrames::GetTransform(float Time, bool bNeedAlignmentFix, bool bReverse)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BakedAnimKeyFrames_GetTransform);
	BE_ASSERT(Time <= TotalTime);

	if (!IsReady())
		return FTransform();

	Time = FMath::Clamp(Time, 0.f, TotalTime);

	const float Distance = (bReverse ? (TotalTime - Time) : Time) / TotalTime * TotalLength;
	const int32 Index = FMath::Clamp(FMath::FloorToInt(Distance / BakedFramesStep), 0, Transforms.Num() - 1);
	const int32 IndexNext = FMath::Min(Index + 1, Transforms.Num() - 1);
	const float Interval = IndexNext == Transforms.Num() - 1
		? TotalLength - Index * BakedFramesStep : BakedFramesStep;
	const float Alpha = Interval > SMALL_NUMBER ? FMath::Clamp((Distance - Index * BakedFramesStep) / Interval, 0.f, 1.f) : 0.f;

	const FTransform& A = Transforms[Index];
	const FTransform& B = Transforms[IndexNext];

	FVector Location = FMath::Lerp(
		A.GetLocation(),
		B.GetLocation(),
		Alpha);

	FQuat Rotation = FQuat::Slerp(
		A.GetRotation(),
		B.GetRotation(),
		Alpha).GetNormalized();

	if (!bNeedAlignmentFix)
	{
		// Currently most assets used in animation are standard content vehicles which require alignment fix.
		// So we apply it by default when baking animation and undo it here if needed - for instance, 
		// for characters or articulated vehicles.
		FQuat UndoAlignmentFix = FQuat(FVector::UpVector, PI / 2);
		FQuat NewRot = Rotation * UndoAlignmentFix;
		NewRot.Normalize();
		Rotation = NewRot;
	}

	if (bReverse)
	{
		// rotate the vehicle 180 degrees to face the opposite direction
		const FVector Up = Rotation.GetUpVector();
		const FQuat FlipQuat(Up, PI); // 180 degrees rotation around local up
		FQuat NewRot = Rotation * FlipQuat;
		NewRot.Normalize();
		Rotation = NewRot;
	}

	return FTransform(Rotation, Location);
}
