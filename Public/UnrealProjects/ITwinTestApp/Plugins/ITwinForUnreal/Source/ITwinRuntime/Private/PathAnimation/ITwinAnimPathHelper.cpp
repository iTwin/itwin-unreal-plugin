/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinAnimPathHelper.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#include <PathAnimation/ITwinAnimPathHelper.h>
#include <Spline/ITwinSplineHelper.h>
#include <PathAnimation/BakedAnimKeyFrames.h>
#include <PathAnimation/PathAnimSampling.h>
#include <PathAnimation/ITwinAnimPathShaderParameters.h>
#include <Helpers/ITwinTracingHelper.h>
#include <ITwinGoogle3DTileset.h>
#include <ITwinIModel.h>
#include <ITwinIModelInternals.h>
#include <ITwinRealityData.h>
#include <Population/ITwinPopulation.h>

#include <Async/Async.h>
#include <Components/SplineComponent.h>
#include <Components/SplineMeshComponent.h>
#include <Engine/World.h>
#include <HAL/PlatformTime.h>
#include <UObject/UObjectGlobals.h>
#include <EngineUtils.h>
#include <Math/RotationMatrix.h>
#include <UObject/UObjectIterator.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <BeHeaders/Compil/EnumSwitchCoverage.h>
#	include <Core/Tools/Log.h>
#	include <SDK/Core/Visualization/RefID.h>
//#   include <SDK/Core/Visualization/PathAnimation.h>
#include <Compil/AfterNonUnrealIncludes.h>


float FAnimPathUpdateState::UpdateDelay = 3.f;

namespace
{
	bool IsCurrentLaneBake(FAnimPathRebakeData const& Data)
	{
		return !Data.bCancelled && Data.World.IsValid() && Data.PathHelper.IsValid() && Data.PathHelper->SplineHelper.IsValid()
			&& Data.Version == Data.PathHelper->GetUpdateState().GetLatestBakingVersion();
	}

	void QueryLaneGround(std::shared_ptr<FAnimPathRebakeData> Data, int32 LaneIndex, TFunction<void()> OnComplete)
	{
		check(IsInGameThread());
		if (!IsCurrentLaneBake(*Data))
		{
			OnComplete();
			return;
		}
		UWorld* World = Data->World.Get();
		FAnimPathLaneData const& Lane = Data->LanesData[LaneIndex];
		FITwinTracingHelper TracingHelper;
		TArray<AActor const*> IgnoredActors;
		ITwin::AppendSplineHelpers(IgnoredActors, World);
		for (TActorIterator<AITwinPopulation> PopulationIt(World); PopulationIt; ++PopulationIt)
			IgnoredActors.Add(*PopulationIt);
		TArray<UPrimitiveComponent*> IgnoredComponents;
		for (TObjectIterator<USplineMeshComponent> MeshIt; MeshIt; ++MeshIt)
			if (MeshIt->GetWorld() == World)
				IgnoredComponents.Add(*MeshIt);
		TracingHelper.AddIgnoredActors(IgnoredActors);
		TracingHelper.AddIgnoredComponents(IgnoredComponents);
		FCollisionQueryParams Params;
		Params.bTraceComplex = true;
		Params.bReturnFaceIndex = true;
		Params.AddIgnoredActors(IgnoredActors);
		Params.AddIgnoredComponents(IgnoredComponents);
		TArray<FITwinTracingHelper::FTraceSegment> Traces;
		TArray<TArray<FHitResult>> IModelHits;
		Traces.Reserve(Lane.OutTransforms.Num());
		IModelHits.SetNum(Lane.OutTransforms.Num());
		TArray<AActor const*> CollisionOnlyActors;
		for (int32 FrameIndex = 0; FrameIndex < Lane.OutTransforms.Num(); ++FrameIndex)
		{
			FVector const Position = Lane.OutTransforms[FrameIndex].GetLocation();
			FITwinTracingHelper::FTraceSegment const InitialTrace{ Position + FVector(0., 0., 200.),
				Position - FVector(0., 0., 10000.) };
			TArray<FHitResult> Hits;
			World->LineTraceMultiByObjectType(Hits, InitialTrace.Start, InitialTrace.End,
				FCollisionObjectQueryParams::AllObjects, Params);
			for (FHitResult const& Hit : Hits)
			{
				ITwinElementID ElementID = ITwin::NOT_ELEMENT;
				if (!FITwinTracingHelper::IsValidAndVisibleImpact(Hit, ElementID))
					continue;
				AActor* HitActor = Hit.GetActor();
				if (Cast<AITwinIModel>(HitActor->GetOwner())
					&& !Hit.ImpactNormal.ContainsNaN() && Hit.ImpactNormal.Z > 0.)
					IModelHits[FrameIndex].Add(Hit);
				if (!ITwin::IsGoogle3DTileset(Cast<ACesium3DTileset>(HitActor))
					&& !Cast<AITwinRealityData>(HitActor->GetOwner())
					&& !Cast<AITwinIModel>(HitActor->GetOwner()))
					CollisionOnlyActors.AddUnique(HitActor);
			}
			if (!IModelHits[FrameIndex].IsEmpty())
				Traces.Add({ Position, Position });
			else
				Traces.Add({ Position + FVector(0., 0., 10000.),
					Position - FVector(0., 0., 10000.) });
		}
		TracingHelper.AddIgnoredActors(CollisionOnlyActors);
		TracingHelper.FindNearestImpactsPrecise(World, Traces,
			[Data, LaneIndex, IModelHits = MoveTemp(IModelHits), OnComplete = MoveTemp(OnComplete)](
				TArray<FHitResult>&& SurfaceHits) mutable
			{
				if (!IsCurrentLaneBake(*Data))
				{
					OnComplete();
					return;
				}
				TArray<int32> InitialIModelCounts;
				InitialIModelCounts.Reserve(IModelHits.Num());
				for (auto& Candidates : IModelHits)
				{
					InitialIModelCounts.Add(Candidates.Num());
					Candidates.RemoveAll([](FHitResult const& Hit)
						{
							ITwinElementID ElementID = ITwin::NOT_ELEMENT;
							return !FITwinTracingHelper::IsValidAndVisibleImpact(Hit, ElementID);
						});
				}
				TArray<bool> RejectedSurfaceHits;
				RejectedSurfaceHits.Init(false, SurfaceHits.Num());
				for (int32 FrameIndex = 0; FrameIndex < SurfaceHits.Num(); ++FrameIndex)
				{
					FHitResult& Hit = SurfaceHits[FrameIndex];
					AActor* HitActor = Hit.GetActor();
					AITwinIModel* HitIModel = HitActor ? Cast<AITwinIModel>(HitActor->GetOwner()) : nullptr;
					if (Hit.bBlockingHit && !Hit.GetComponent() && HitIModel)
					{
						if (!GetInternals(*HitIModel).IsVisibleAtPoint(ITwin::NOT_ELEMENT, Hit.ImpactPoint))
						{
							RejectedSurfaceHits[FrameIndex] = true;
							Hit = FHitResult();
						}
						continue;
					}
					ITwinElementID ElementID = ITwin::NOT_ELEMENT;
					if (!FITwinTracingHelper::IsValidAndVisibleImpact(Hit, ElementID))
					{
						RejectedSurfaceHits[FrameIndex] = Hit.bBlockingHit;
						Hit = FHitResult();
					}
				}
				Async(EAsyncExecution::ThreadPool,
					[Data, LaneIndex, IModelHits = MoveTemp(IModelHits), SurfaceHits = MoveTemp(SurfaceHits),
						InitialIModelCounts = MoveTemp(InitialIModelCounts),
						RejectedSurfaceHits = MoveTemp(RejectedSurfaceHits), OnComplete = MoveTemp(OnComplete)]() mutable
					{
						constexpr int32 MaxFallbackLogs = 20;
						FAnimPathLaneData& Lane = Data->LanesData[LaneIndex];
						Lane.OutGroundFallbacks.Init(false, Lane.OutTransforms.Num());
						std::optional<double> PreviousHeightOffset;
						if (Lane.OutTransforms.Num() > 1)
						{
							FVector const NextPosition = Lane.OutTransforms[1].GetLocation();
							FHitResult NextHit;
							if (PathAnimHelpers::SelectRoadHit(NextPosition, IModelHits[1], SurfaceHits[1],
								std::nullopt, NextHit))
								PreviousHeightOffset = NextHit.ImpactPoint.Z - NextPosition.Z;
						}
						FQuat const AlignmentFix(FVector::UpVector, 3 * PI / 2);
						int32 FallbackCount = 0;
						for (int32 FrameIndex = 0; FrameIndex < Lane.OutTransforms.Num(); ++FrameIndex)
						{
							FTransform& Frame = Lane.OutTransforms[FrameIndex];
							FVector const SplinePosition = Frame.GetLocation();
							FHitResult GroundHit;
							if (!PathAnimHelpers::SelectRoadHit(SplinePosition, IModelHits[FrameIndex],
								SurfaceHits[FrameIndex], PreviousHeightOffset, GroundHit))
							{
								Lane.OutGroundFallbacks[FrameIndex] = true;
								++FallbackCount;
								if (FallbackCount <= MaxFallbackLogs)
								{
									FHitResult const& SurfaceHit = SurfaceHits[FrameIndex];
									char const* Reason = SurfaceHit.bBlockingHit || !IModelHits[FrameIndex].IsEmpty()
										? "candidate rejected by continuity or invalid data"
										: RejectedSurfaceHits[FrameIndex] ? "surface hit rejected by visibility"
										: InitialIModelCounts[FrameIndex] > 0 ? "iModel hit invalidated; precise retry was skipped"
										: "no valid ground candidate";
									BE_LOGW("PathAnim", "Ground fallback: reason=" << Reason << ", lane=" << LaneIndex
										<< ", frame=" << FrameIndex << ", spline_cm=(" << SplinePosition.X
										<< ", " << SplinePosition.Y << ", " << SplinePosition.Z
										<< "), iModel_hits_before_validation=" << InitialIModelCounts[FrameIndex]
										<< ", iModel_hits_after_validation=" << IModelHits[FrameIndex].Num()
										<< ", surface_hit=" << SurfaceHit.bBlockingHit
										<< ", surface_rejected_by_visibility=" << RejectedSurfaceHits[FrameIndex]
										<< ", surface_z_cm=" << (SurfaceHit.bBlockingHit ? SurfaceHit.ImpactPoint.Z : 0.)
										<< ", has_previous_offset=" << PreviousHeightOffset.has_value()
										<< ", previous_offset_cm=" << PreviousHeightOffset.value_or(0.));
									for (FHitResult const& IModelHit : IModelHits[FrameIndex])
										BE_LOGW("PathAnim", "Rejected iModel candidate: lane=" << LaneIndex
											<< ", frame=" << FrameIndex << ", z_cm=" << IModelHit.ImpactPoint.Z
											<< ", normal_z=" << IModelHit.ImpactNormal.Z);
								}
								continue;
							}
							PreviousHeightOffset = GroundHit.ImpactPoint.Z - SplinePosition.Z;
							FVector const Forward = (Frame.GetRotation() * AlignmentFix.Inverse()).GetForwardVector();
							FVector Up = GroundHit.ImpactNormal.GetSafeNormal();
							if (Up.ContainsNaN() || Up.IsNearlyZero())
								Up = FVector::UpVector;
							Frame.SetLocation(FVector(SplinePosition.X, SplinePosition.Y, GroundHit.ImpactPoint.Z));
							Frame.SetRotation(FRotationMatrix::MakeFromZX(Up, Forward).ToQuat() * AlignmentFix);
						}
						int32 const InterpolatedCount = PathAnimHelpers::InterpolateGroundFallbackHeights(
							Lane.OutTransforms, Lane.OutGroundFallbacks);
						if (FallbackCount > MaxFallbackLogs)
							BE_LOGW("PathAnim", "Lane " << LaneIndex << ": "
								<< (FallbackCount - MaxFallbackLogs) << " additional ground fallback logs suppressed");
						BE_LOGI("PathAnim", "Baked lane " << LaneIndex << ": " << Lane.OutTransforms.Num()
							<< " keyframes, " << FallbackCount << " ground fallbacks ("
							<< InterpolatedCount << " interpolated)");
						AsyncTask(ENamedThreads::GameThread, MoveTemp(OnComplete));
					});
			}, UBakedAnimKeyFrames::GetBakedFramesStep());
	}
}

struct UITwinAnimPathHelper::FImpl
{
	UITwinAnimPathHelper& Owner;

	//FString PathName; // do we need to rename paths?
	AdvViz::SDK::IAnimationPathInfoPtr PathProp;
	TArray<TObjectPtr<UBakedAnimKeyFrames> > BakedFramesPerLane;
	std::shared_ptr<FAnimPathRebakeData> ActiveAsyncBakingData;
	TArray<FString> Objects; // same as 'objects' of PathProp but in FString format
	// Spline length at the moment of last baking (used to detect if spline length
	// has changed and significantly after edition and therefore path repopulation is required)
	float BakedSplineLength = 0.f;
	bool IsPaused = false;

	FImpl(UITwinAnimPathHelper& InOwner)
		: Owner(InOwner)
	{}

	void BakeAnimation(AdvViz::SDK::ISplinePtr Spline);
	void FinalizeAsyncBaking(const TArray<FAnimPathLaneData>& LanesData);
	UBakedAnimKeyFrames* GetBakedFrames(int laneIdx);
	void UpdateBakedAnimationSpeed();

	void SetAsyncBakingData(const std::shared_ptr<FAnimPathRebakeData>& Data)
	{
		CancelAsyncBaking();
		ActiveAsyncBakingData = Data;
	}
	void ClearAsyncBakingData(const std::shared_ptr<FAnimPathRebakeData>& Data)
	{
		if (ActiveAsyncBakingData == Data)
			ActiveAsyncBakingData.reset();
	}
	void CancelAsyncBaking()
	{
		if (ActiveAsyncBakingData)
		{
			ActiveAsyncBakingData->bCancelled = true;
			ActiveAsyncBakingData.reset();
		}
	}
	
	FAnimPathUpdateState& GetUpdateState() { return UpdateState; }
	bool IsReady() const { return UpdateState.IsReady(); }

private:
	void ReserveBakedAnimKeyFramesStorage();
	FAnimPathUpdateState UpdateState;
};

void UITwinAnimPathHelper::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	auto* Helper = static_cast<UITwinAnimPathHelper*>(InThis);
	if (!Helper || !Helper->Impl)
		return;

	for (TObjectPtr<UBakedAnimKeyFrames>& BakedFrames : Helper->Impl->BakedFramesPerLane)
		Collector.AddReferencedObject(BakedFrames, Helper);
}

//bool UITwinAnimPathHelper::FImpl::HasBakedAnimation() const
//{
//	if (lastBakingRequestTime > 0)
//		return false; // baking is requested and not yet processed
//	if (BakedFramesPerLane.Num() == 0 || BakedFramesPerLane.Num() != Owner.GetFullLaneCount())
//		return false;
//	for (int i = 0; i < BakedFramesPerLane.Num(); ++i)
//		if (!BakedFramesPerLane[i] || !BakedFramesPerLane[i]->IsReady())
//			return false;
//	return true;
//}

void UITwinAnimPathHelper::FImpl::ReserveBakedAnimKeyFramesStorage()
{
	if (BakedFramesPerLane.Num() == Owner.GetFullLaneCount())
		return;

	BakedFramesPerLane.SetNum(Owner.GetFullLaneCount());
	for (int i = 0; i < BakedFramesPerLane.Num(); ++i)
	{
		if (!IsValid(BakedFramesPerLane[i].Get()))
			BakedFramesPerLane[i] = NewObject<UBakedAnimKeyFrames>(&Owner);
	}
}

void UITwinAnimPathHelper::FImpl::UpdateBakedAnimationSpeed()
{
	for (int i = 0; i < BakedFramesPerLane.Num(); ++i)
		if (IsValid(BakedFramesPerLane[i].Get()))
			BakedFramesPerLane[i]->SetSpeed(Owner.GetLaneSpeed(i));
}

//void UITwinAnimPathHelper::FImpl::InvalidateBakedAnimation()
//{
//	lastBakingRequestTime = Owner.GetWorld()->GetRealTimeSeconds();
//
//	ReserveBakedAnimKeyFramesStorage();
//
//	for (int i = 0; i < BakedFramesPerLane.Num(); ++i)
//		BakedFramesPerLane[i]->MarkForUpdate();
//}

void UITwinAnimPathHelper::FImpl::BakeAnimation(AdvViz::SDK::ISplinePtr Spline)
{
	ReserveBakedAnimKeyFramesStorage();

	const double BakeStartTime = FPlatformTime::Seconds();
	auto splineInst = Spline->GetRAutoLock();
	UWorld* World = Owner.GetWorld();
	AITwinSplineHelper* AnimSpline = PathAnimHelpers::FindAnimationSpline(World, splineInst->GetId());
	USplineComponent* UESpline = AnimSpline ? AnimSpline->GetSplineComponent() : nullptr;
	TArray<PathAnimHelpers::FSampledSpline> SampleCache;
	for (int32 i = 0; i < BakedFramesPerLane.Num(); ++i)
		if (IsValid(BakedFramesPerLane[i].Get()))
			BakedFramesPerLane[i]->BakeSpline(World, AnimSpline, UESpline, Owner.GetLaneSpeed(i), i,
				Owner.GetLaneOffset(i, false), SampleCache);
	BE_LOGI("PathAnim", "BakeSpline benchmark (all lanes, including lookup and sampling): "
		<< (FPlatformTime::Seconds() - BakeStartTime) * 1000.0 << " ms");
}

void UITwinAnimPathHelper::BakeAnimation()
{
	if (!ensure(SplineHelper.IsValid()) || SplineHelper->GetNumberOfSplinePoints() < 2)
		return;
	Impl->BakeAnimation(SplineHelper->GetAVizSpline());
	Impl->BakedSplineLength = SplineHelper->GetSplineComponent()->GetSplineLength();
}

void UITwinAnimPathHelper::BakeAnimationAsyncData(std::shared_ptr<FAnimPathRebakeData> Data, TFunction<void()> OnComplete)
{
	if (!Data || Data->bCancelled || !PathAnimHelpers::IsValidSpline(Data->SplineCurves))
	{
		AsyncTask(ENamedThreads::GameThread, MoveTemp(OnComplete));
		return;
	}
	const bool bHasOffsetLane = Data->LanesData.ContainsByPredicate(
		[](const FAnimPathLaneData& Lane) { return FMath::Abs(Lane.LaneOffset) > KINDA_SMALL_NUMBER; });
	float SamplingStep = UBakedAnimKeyFrames::GetSamplingStep(Data->bHasCurvedIntervals, bHasOffsetLane);
	TArray<PathAnimHelpers::FPathSample> Samples;
	const float SplineLength = PathAnimHelpers::SampleSpline(Data->SplineCurves, Data->ComponentToWorld,
		SamplingStep, nullptr, Samples);
	for (int32 i = 0; i < Data->LanesData.Num(); ++i)
	{
		if (Data->bCancelled)
			return;
		PathAnimHelpers::PrecomputeKeyFrames(nullptr, Samples, SamplingStep, SplineLength,
			Data->LanesData[i].LaneOffset, Data->LanesData[i].OutTransforms, Data->LanesData[i].OutLength);
		if (Data->bCancelled)
			return;
		BE_LOGI("PathAnim", "Successfully baked " << Data->LanesData[i].OutTransforms.Num()
			<< " keyframes for lane " << i
			<< ", final lane length is " << 0.01 * Data->LanesData[i].OutLength << "m");
	}
	AsyncTask(ENamedThreads::GameThread, [Data, OnComplete = MoveTemp(OnComplete)]() mutable
		{
			if (!IsCurrentLaneBake(*Data) || Data->LanesData.IsEmpty())
			{
				OnComplete();
				return;
			}
			auto RemainingLanes = MakeShared<int32>(Data->LanesData.Num());
			auto LaneComplete = [RemainingLanes, OnComplete = MoveTemp(OnComplete)]()
				{
					if (--(*RemainingLanes) == 0)
						OnComplete();
				};
			for (int32 LaneIndex = 0; LaneIndex < Data->LanesData.Num(); ++LaneIndex)
				QueryLaneGround(Data, LaneIndex, LaneComplete);
		});
}

void UITwinAnimPathHelper::FImpl::FinalizeAsyncBaking(const TArray<FAnimPathLaneData>& LanesData)
{
	ReserveBakedAnimKeyFramesStorage();

	for (int32 i = 0; i < BakedFramesPerLane.Num(); ++i)
		if (IsValid(BakedFramesPerLane[i].Get()))
			BakedFramesPerLane[i]->CopyFromData(i, LanesData[i].LaneSpeed, LanesData[i].OutLength, LanesData[i].OutTransforms);
}

void UITwinAnimPathHelper::FinalizeAsyncBaking(const TArray<FAnimPathLaneData> &LanesData)
{
	Impl->FinalizeAsyncBaking(LanesData);
	Impl->BakedSplineLength = SplineHelper->GetSplineComponent()->GetSplineLength();
}

UBakedAnimKeyFrames* UITwinAnimPathHelper::FImpl::GetBakedFrames(int laneIdx)
{
	if (BakedFramesPerLane.IsValidIndex(laneIdx))
		return BakedFramesPerLane[laneIdx].Get();
	return nullptr;
}

UBakedAnimKeyFrames* UITwinAnimPathHelper::GetBakedFrames(int laneIdx/* = 0*/)
{
	return Impl->GetBakedFrames(laneIdx);
}

void UITwinAnimPathHelper::SetAsyncBakingData(const std::shared_ptr<FAnimPathRebakeData>& Data)
{
	if (Impl)
		Impl->SetAsyncBakingData(Data);
}

void UITwinAnimPathHelper::ClearAsyncBakingData(const std::shared_ptr<FAnimPathRebakeData>& Data)
{
	if (Impl)
		Impl->ClearAsyncBakingData(Data);
}

void UITwinAnimPathHelper::CancelAsyncBaking()
{
	if (Impl)
		Impl->CancelAsyncBaking();
}

FTransform UITwinAnimPathHelper::GetStartTransform(int laneIdx, bool bNeedAlignmentFix) const
{
	if (auto Frames = Impl->GetBakedFrames(laneIdx))
		if (Frames->IsReady())
			return Frames->GetTransform(0.f, bNeedAlignmentFix, IsInvDirLane(laneIdx));
	return FTransform(SplineHelper->GetSplineComponent()->GetLocationAtDistanceAlongSpline(0.0, ESplineCoordinateSpace::World));
}

FAnimPathUpdateState& UITwinAnimPathHelper::GetUpdateState()
{
	return Impl->GetUpdateState();
}

bool UITwinAnimPathHelper::IsReady() const
{
	return Impl->IsReady();
}

float UITwinAnimPathHelper::GetLaneLength(int laneIdx) const
{
	if (auto Frames = Impl->GetBakedFrames(laneIdx))
		if (Frames->IsReady())
			return Frames->GetTotalLength();
	return GetSplineLength();
}

float UITwinAnimPathHelper::GetSplineLength() const
{
	return SplineHelper.IsValid() ? SplineHelper->GetSplineComponent()->GetSplineLength() : 0.f;
}

float UITwinAnimPathHelper::GetBakedSplineLength() const
{
	return Impl->BakedSplineLength;
}

void UITwinAnimPathHelper::Init(AITwinSplineHelper* InSplineHelper, AdvViz::SDK::IAnimationPathInfoPtr InPathProp)
{
	SplineHelper = InSplineHelper;

	Impl = MakePimpl<FImpl>(*this);
	Impl->PathProp = InPathProp;
	
	// TODO: apply the following right after spline tool activation
	UpdateSpline();

	if (SplineHelper.IsValid())
	{
		// Fill shader parameters for path animation (e.g. lane count, lane width, separator width, etc.)
		auto PathProp = Impl->PathProp->GetRAutoLock();

		// we don't want to apply those values to the mesh components yet: wewill send all values at once
		// afterwards, to avoid multiple updates of the mesh components.
		constexpr bool bApplyToMeshComponents = false;
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::NumLanes,
			static_cast<float>(PathProp->GetLaneCount()),
			bApplyToMeshComponents);
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::LaneWidth,
			PathProp->GetLaneWidth(),
			bApplyToMeshComponents);
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::CentralSpacing,
			PathProp->GetSepWidth(),
			bApplyToMeshComponents);
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::TwoWay,
			PathProp->IsOneWay() ? 0.f : 1.f,
			bApplyToMeshComponents);
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::LeftHandDrive,
			PathProp->HasInvDir() ? 1.f : 0.f,
			bApplyToMeshComponents);
		// Then update meshes with all shader parameters at once.
		SplineHelper->TransferPathAnimShaderParametersToMeshes();
	}
}

AdvViz::SDK::RefID UITwinAnimPathHelper::GetPathRefID() const
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	return pathProp->GetId();
}

AdvViz::SDK::RefID UITwinAnimPathHelper::GetSplineRefID() const
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	return pathProp->GetSplineId();
}

//AdvViz::SDK::RefID UITwinAnimPathHelper::GetInstanceGroupRefID() const
//{
//	auto pathProp = Impl->PathProp->GetAutoLock();
//	return pathProp->GetInstGroupId();
//}

void UITwinAnimPathHelper::UpdateSpline()
{
	if (!SplineHelper.IsValid())
		return;
	SplineHelper->SetClosedLoop(IsLoop());
}

void UITwinCrowdAnimPathHelper::UpdateSpline()
{
	if (!SplineHelper.IsValid())
		return;

	SplineHelper->SetClosedLoop(IsLoop());
	SplineHelper->SetFixedSplineWidth(GetRoadWidth());
}

const TArray<FString>& UITwinAnimPathHelper::Get3DObjectPaths() const
{
	return Impl->Objects;
}

void UITwinAnimPathHelper::Get3DObjects(TArray<FString>& Assets) const
{
	Assets.Empty();
	std::vector<std::string> paths;
	auto pathProp = Impl->PathProp->GetRAutoLock();
	pathProp->GetObjects(paths);
	for (auto path : paths)
	{
		Assets.Add(UTF8_TO_TCHAR(path.c_str()));
	}
}

void UITwinAnimPathHelper::Set3DObjects(const TArray<FString>& Assets)
{
	Impl->Objects.Empty();
	std::vector<std::string> paths;
	for (auto Asset : Assets)
	{
		paths.push_back(TCHAR_TO_UTF8(*Asset));

		//TArray<FString> Parts;
		//Asset.ParseIntoArray(Parts, TEXT("###"), /*InCullEmpty=*/false);
		//if (Parts.Num() > 2)
		//	Impl->Objects.Add(Parts[2]);
		Impl->Objects.Add(Asset);
	}
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetObjects(paths);
}

void UITwinAnimPathHelper::Set3DObjectsFromProps()
{
	std::vector<std::string> paths;
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->GetObjects(paths);
	Impl->Objects.Empty();
	for (auto path : paths)
	{
		FString Asset(UTF8_TO_TCHAR(path.c_str()));

		//TArray<FString> Parts;
		//Asset.ParseIntoArray(Parts, TEXT("###"), /*InCullEmpty=*/false);
		//if (Parts.Num() > 2)
		//	Impl->Objects.Add(Parts[2]);
		Impl->Objects.Add(Asset);
	}
}

FString UITwinAnimPathHelper::GetRandomObjectPath() const
{
	static FRandomStream RandomStream(reinterpret_cast<uintptr_t>(SplineHelper.Get()));
	if (Impl->Objects.Num() == 0)
		return FString();
	if (!CanHaveMultipleObjects())
	{
		ensure(Impl->Objects.Num() == 1);
		return Impl->Objects[0];
	}
	return Impl->Objects[RandomStream.RandRange(0, Impl->Objects.Num() - 1)];
}

bool UITwinAnimPathHelper::IsPaused() const
{
	return Impl->IsPaused;
}

void UITwinAnimPathHelper::SetPaused(bool bInIsPaused)
{
	Impl->IsPaused = bInIsPaused;
}

bool UITwinAnimPathHelper::IsVisible() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->IsEnabled();
}

void UITwinAnimPathHelper::SetVisible(bool bInIsVisible)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetIsEnabled(bInIsVisible);
}

bool UITwinAnimPathHelper::HasInvDirection() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->HasInvDir();
}

void UITwinAnimPathHelper::SetInvDirection(bool bInInvDirection)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetInvDir(bInInvDirection);

	if (SplineHelper.IsValid())
	{
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::LeftHandDrive, bInInvDirection ? 1.f : 0.f);
	}
}

bool UITwinAnimPathHelper::IsLoop() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->IsLooping();
}

void UITwinAnimPathHelper::SetIsLoop(bool bInIsLoop)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetIsLooping(bInIsLoop);
}

////////////////////////////////////////////////
// UITwinObjectAnimPathHelper

float UITwinObjectAnimPathHelper::GetSpeed() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetSpeed();
}

void UITwinObjectAnimPathHelper::SetSpeed(float InSpeed)
{
	InSpeed = std::max(30.f, InSpeed); // Set min speed to ~1km
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetSpeed(InSpeed);
	Impl->UpdateBakedAnimationSpeed();
}

float UITwinObjectAnimPathHelper::GetDelay() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetStartTime();
}

void UITwinObjectAnimPathHelper::SetDelay(float InDelay)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetStartTime(InDelay);
}

EITwinAnimPathRepeatMode UITwinObjectAnimPathHelper::GetRepeatMode() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return static_cast<EITwinAnimPathRepeatMode>(pathProp->GetRepeatMode());
}

void UITwinObjectAnimPathHelper::SetRepeatMode(EITwinAnimPathRepeatMode InRepeatMode)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetRepeatMode(static_cast<int>(InRepeatMode));
}

////////////////////////////////////////////////
// UITwinCrowdAnimPathHelper

float UITwinCrowdAnimPathHelper::GetSpeed() const
{
	// TODO: manage speed per lane, like in traffic?
	return 300.f;
}

bool UITwinCrowdAnimPathHelper::IsOneWay() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->IsOneWay();
}

void UITwinCrowdAnimPathHelper::SetOneWay(bool bInOneWay)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetOneWay(bInOneWay);

	if (SplineHelper.IsValid())
	{
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::TwoWay, bInOneWay ? 0.f : 1.f);
	}
}

int UITwinCrowdAnimPathHelper::GetLaneCount() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetLaneCount();
}

void UITwinCrowdAnimPathHelper::SetLaneCount(int InLaneCount)
{
	// We should have always at least one lane.
	if (InLaneCount < 1)
		InLaneCount = 1;

	auto pathProp = Impl->PathProp->GetAutoLock();
	auto oldLaneCount = pathProp->GetLaneCount();
	pathProp->SetLaneCount(InLaneCount);

	// Manage speed when switching between one-lane and multi-lane roads.
	if (oldLaneCount == 1 && InLaneCount > 1)
	{
		pathProp->SetMinSpeed(pathProp->GetSpeed());
		pathProp->SetMaxSpeed(pathProp->GetSpeed() + 833.f); // ~30km/h more
	}
	else if (oldLaneCount > 1 && InLaneCount == 1)
	{
		pathProp->SetSpeed(pathProp->GetMinSpeed());
	}

	if (SplineHelper.IsValid())
	{
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::NumLanes, static_cast<float>(InLaneCount));
	}
}

float UITwinCrowdAnimPathHelper::GetLaneWidth() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetLaneWidth();
}

void UITwinCrowdAnimPathHelper::SetLaneWidth(float InLaneWidth)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetLaneWidth(InLaneWidth);

	if (SplineHelper.IsValid())
	{
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::LaneWidth, InLaneWidth);
	}
}

float UITwinCrowdAnimPathHelper::GetDensity() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetDensity();
}

void UITwinCrowdAnimPathHelper::SetDensity(float InDensity)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetDensity(InDensity);
}

////////////////////////////////////////////////
// UITwinTrafficAnimPathHelper

float UITwinTrafficAnimPathHelper::GetSeparatorWidth() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetSepWidth();
}

void UITwinTrafficAnimPathHelper::SetSeparatorWidth(float InSeparatorWidth)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetSepWidth(InSeparatorWidth);

	if (SplineHelper.IsValid())
	{
		SplineHelper->SetPathAnimShaderScalarParameterValue(
			EITwinAnimPathShaderScalarParam::CentralSpacing, InSeparatorWidth);
	}
}

float UITwinTrafficAnimPathHelper::GetSpeed() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetSpeed();
}

void UITwinTrafficAnimPathHelper::SetSpeed(float InSpeed)
{
	InSpeed = std::max(30.f, InSpeed); // Set min speed to ~1km
	auto pathProp = Impl->PathProp->GetAutoLock();
	pathProp->SetSpeed(InSpeed);
	Impl->UpdateBakedAnimationSpeed();
}

float UITwinTrafficAnimPathHelper::GetMinSpeed() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetMinSpeed();
}

void UITwinTrafficAnimPathHelper::SetMinSpeed(float InSpeed)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	InSpeed = std::min(std::max(30.f, InSpeed), (float)pathProp->GetMaxSpeed());
	pathProp->SetMinSpeed(InSpeed);
	Impl->UpdateBakedAnimationSpeed();
}

float UITwinTrafficAnimPathHelper::GetMaxSpeed() const
{
	auto pathProp = Impl->PathProp->GetRAutoLock();
	return pathProp->GetMaxSpeed();
}

void UITwinTrafficAnimPathHelper::SetMaxSpeed(float InSpeed)
{
	auto pathProp = Impl->PathProp->GetAutoLock();
	InSpeed = std::max((float)pathProp->GetMinSpeed(), InSpeed);
	pathProp->SetMaxSpeed(InSpeed);
	Impl->UpdateBakedAnimationSpeed();
}

bool UITwinCrowdAnimPathHelper::IsSlowLane(int laneIdx) const
{
	int nbSlowLanes = std::max(IsOneWay() ? GetFullLaneCount() / 2 : GetFullLaneCount() / 4, 1);
	if (IsOneWay())
		return HasInvDirection() ? (laneIdx < nbSlowLanes) : (laneIdx >= GetFullLaneCount() - nbSlowLanes);
	else
		return laneIdx < nbSlowLanes || laneIdx >= GetFullLaneCount() - nbSlowLanes;
}

bool UITwinCrowdAnimPathHelper::IsInvDirLane(int laneIdx) const
{
	//if (hasAlternatingLanes && !IsOneWay())
	//	return laneIdx % 2 == 1; // TODO: for pedestrian traffic
	//else
		return !IsOneWay() && ((HasInvDirection() && (laneIdx >= GetFirstRightLaneIndex())) || (!HasInvDirection() && (laneIdx < GetFirstRightLaneIndex())));
}

float UITwinTrafficAnimPathHelper::GetLaneSpeed(int laneIdx) const
{
	if (GetLaneCount() == 1)
		return GetSpeed();

	// distribute the speed range among faster and slower lanes
	float speed(GetMinSpeed());
	float speedDelta(GetMaxSpeed() - GetMinSpeed());
	if (speedDelta > 0.f)
	{
		if (IsOneWay())
		{
			if (GetLaneCount() > 1)
			{
				int laneID = HasInvDirection() ? laneIdx : GetLaneCount() - 1 - laneIdx; // laneID=0 - slowest lane, laneID=(nbLanes-l) - fastest lane
				speed += speedDelta * laneID / (GetLaneCount() - 1);
			}
		}
		else
		{
			if (laneIdx < GetFirstRightLaneIndex() && GetFirstRightLaneIndex() > 1)
				speed += speedDelta * laneIdx / (GetFirstRightLaneIndex() - 1);
			else if (laneIdx >= GetFirstRightLaneIndex() && GetFirstRightLaneIndex() < GetFullLaneCount() - 1)
				speed += speedDelta * (GetFullLaneCount() - 1 - laneIdx) / (GetFullLaneCount() - GetFirstRightLaneIndex() - 1);
		}
	}

	return speed;
}

float UITwinTrafficAnimPathHelper::GetLaneDensity(int laneIdx) const
{
	float laneDensity(GetDensity());

	// Slightly increase density on slower lanes and decrease on faster ones if traffic is not intense.
	// Lanes are numbered from left to write (laneIdx=0 corresponds to the leftmost lane).
	if (laneDensity < 0.8f)
	{
		float coef(0.5f);
		if (IsOneWay())
		{
			if (GetLaneCount() > 1)
			{
				coef = HasInvDirection() ? 1.f - laneIdx / (float)(GetLaneCount() - 1)
					: laneIdx / (float)(GetLaneCount() - 1);
			}
		}
		else
		{
			if (laneIdx < GetFirstRightLaneIndex() && GetFirstRightLaneIndex() > 1)
				coef = 1.f - laneIdx / (float)(GetFirstRightLaneIndex() - 1);
			else if (laneIdx >= GetFirstRightLaneIndex() && GetFirstRightLaneIndex() < GetFullLaneCount() - 1)
				coef = 1.f - (GetFullLaneCount() - 1 - laneIdx) / (float)(GetFullLaneCount() - 1 - GetFirstRightLaneIndex());
		}
		laneDensity += 0.2f * coef - 0.1f;
		if (GetDensity() <= 0.1f)
			laneDensity = std::max(laneDensity, GetDensity());
	}

	return laneDensity;
}

float UITwinCrowdAnimPathHelper::GetLaneOffset(int laneIdx, bool bAddRandomVariation) const
{
	float posOffset = IsOneWay() ? (laneIdx + 0.5f - 0.5f * GetLaneCount()) * GetLaneWidth()
		: (laneIdx + 0.5f - GetFirstRightLaneIndex()) * GetLaneWidth();
	// Take into account separator width (if any)
	if (!IsOneWay() && GetSeparatorWidth() > 0.f)
		posOffset += (laneIdx < GetFirstRightLaneIndex()) ? -0.5f * GetSeparatorWidth() : 0.5f * GetSeparatorWidth();

	if (bAddRandomVariation)
	{
		// Slightly shift each vehicle from the main axis to avoid the vehicles being strictly aligned
		// (but leave at least 1.5m distance between the cars)
		float vehicleWidth = 200; // TODO: taking 2m here but can also use real object width
		float widthDiff(GetLaneWidth() - vehicleWidth - 1.5f);
		if (widthDiff > KINDA_SMALL_NUMBER)
			posOffset += (FMath::FRand() - 0.5f) * widthDiff;
	}

	return posOffset;
}

float UITwinTrafficAnimPathHelper::GetMinInterObjectDistance(int laneIdx, bool bDrive/* = false*/) const
{
	// Minimum allowed distance between objects depends on object speed;
	// that means that 100% lane density at low speed will result in more instances
	// that at high speed.
	float speed = std::clamp(0.036f * GetLaneSpeed(laneIdx), 1.f, 130.f); // convert speed from cm/s to km/h and clamp to [1,130]
	float lowSpeedDistance(50.f); // at least 0.5m when speed is 1km/h or less
	float highSpeedDistance(bDrive ? 300.f : 500.f); // at least 5m when speed is 130km/h or more (3m if driving a vehicle)
	return (highSpeedDistance * (speed - 1.f) + lowSpeedDistance * (130.f - speed)) / 129.f;
}

