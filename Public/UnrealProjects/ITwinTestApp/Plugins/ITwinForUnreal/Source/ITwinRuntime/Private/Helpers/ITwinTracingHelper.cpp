/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinTracingHelper.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#include <Helpers/ITwinTracingHelper.h>

#include <Compil/IsUsingBentleyUnreal.h>
#include <ITwinIModel.h>
#include <ITwinIModelInternals.h>
#include <ITwinMetadataConstants.h>
#include <ITwinRealityData.h>
#include <ITwinGoogle3DTileset.h>
#include <ITwinTilesetAccess.h>

#include <CesiumGeoreference.h>
#include <CesiumMetadataPickingBlueprintLibrary.h>
#include <CesiumMetadataValue.h>

#include <Camera/CameraTypes.h>
#include <Components/PrimitiveComponent.h>
#include <Containers/Ticker.h>
#include <Engine/GameViewportClient.h>
#include <Engine/LocalPlayer.h>
#include <Engine/World.h>
#include <EngineUtils.h>
#include <GameFramework/PlayerController.h>
#include <RHIGlobals.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <Core/Tools/Log.h>
#include <Compil/AfterNonUnrealIncludes.h>

#if WITH_EDITOR
#include <EditorModeManager.h>
#include <EditorViewportClient.h>
#endif


struct FITwinTracingHelper::FImpl
{
	TArray<FHitResult> AllHits;
	FComponentQueryParams QueryParams;

	FImpl() {
		QueryParams.bReturnFaceIndex = true;
	}
	bool LineTraceMulti(UWorld const* World, FVector const& TraceStart, FVector const& TraceEnd);
};

bool FITwinTracingHelper::FImpl::LineTraceMulti(UWorld const* World,
	FVector const& TraceStart, FVector const& TraceEnd)
{
	AllHits.Reset();
	// Note: to get "back hits" as well, the static mesh component's UBodySetup::bDoubleSidedGeometry must be set to true
	return World->LineTraceMultiByObjectType(AllHits, TraceStart, TraceEnd,
			FCollisionObjectQueryParams::AllObjects, QueryParams);
}

FITwinTracingHelper::FITwinTracingHelper()
	: Impl(MakePimpl<FImpl>())
{
}

void FITwinTracingHelper::AddIgnoredActors(const TArray<AActor*>& ActorsToIgnore)
{
	Impl->QueryParams.AddIgnoredActors(ActorsToIgnore);
}

void FITwinTracingHelper::AddIgnoredActors(const TArray<const AActor*>& ActorsToIgnore)
{
	Impl->QueryParams.AddIgnoredActors(ActorsToIgnore);
}

void FITwinTracingHelper::AddIgnoredComponents(const TArray<UPrimitiveComponent*>& ComponentsToIgnore)
{
	Impl->QueryParams.AddIgnoredComponents(ComponentsToIgnore);
}

/*static*/
bool FITwinTracingHelper::GetRayFromMousePosition(UWorld const* World,
	FVector2D& MousePosition,
	FITwinRayTraceInput& OutTraceInput,
	std::optional<FVector2D> const& CustomMousePosition /*= std::nullopt*/)
{
	if (!World)
		return false;
	APlayerController* PlayerController = World->GetFirstPlayerController();
	if (PlayerController) // in-game/PIE
	{
		if (CustomMousePosition)
			MousePosition = *CustomMousePosition;
		else
		{
			ULocalPlayer* LocalPlayer = PlayerController->GetLocalPlayer();
			if (!LocalPlayer || !LocalPlayer->ViewportClient)
				return false;
			else if (!LocalPlayer->ViewportClient->GetMousePosition(MousePosition))
				return false;
		}
		FVector WorldLoc, WorldDir;
		if (!PlayerController->DeprojectScreenPositionToWorld(MousePosition.X, MousePosition.Y, WorldLoc, WorldDir))
			return false;
		OutTraceInput.TraceStart = WorldLoc;
		OutTraceInput.TraceDirection = WorldDir;
	}
	else
	{
#if WITH_EDITOR
		ensure(!CustomMousePosition); // TODO: unimplemented
		auto const& ModeTools = GLevelEditorModeTools();
		auto VpClient = ModeTools.GetHoveredViewportClient();
		if (!VpClient)
			VpClient = ModeTools.GetFocusedViewportClient();
		if (!VpClient)
			return false;
		FViewportCursorLocation const EdCursorLoc = VpClient->GetCursorWorldLocationFromMousePos();
		OutTraceInput.TraceStart = EdCursorLoc.GetOrigin();
		OutTraceInput.TraceDirection = EdCursorLoc.GetDirection();
		MousePosition = EdCursorLoc.GetCursorPos();
#else
		return false;
#endif
	}
	return true;
}

/*static*/
int32 FITwinTracingHelper::GetRayTraceInputsFromScreenRatios(const UObject* WorldContextObject,
	TArray<FVector2d> const& InScreenRatios,
	TArray<FITwinRayTraceInput>& OutTraceInputs)
{
	if (InScreenRatios.IsEmpty())
	{
		ensureMsgf(false, TEXT("wrong input: missing ratio(s)"));
		return 0;
	}
	UWorld const* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	if (!ensure(World))
		return 0;
	APlayerController const* PlayerController = World->GetFirstPlayerController();
	if (!PlayerController)
		return 0;

	int32 Width(0), Height(0);
	PlayerController->GetViewportSize(Width, Height);
	if (Width <= 0 || Height <= 0)
		return 0;

	OutTraceInputs.Reserve(InScreenRatios.Num());
	for (FVector2d const& ScreenRatio : InScreenRatios)
	{
		ensureMsgf(ScreenRatio.X >= 0 && ScreenRatio.X <= 1 && ScreenRatio.Y >= 0 && ScreenRatio.Y <= 1,
			TEXT("wrong input: ratio should be between 0 and 1"));
		FVector2D const ScreenPos(Width * ScreenRatio.X, Height * ScreenRatio.Y);
		FITwinRayTraceInput TraceInput;
		if (!UGameplayStatics::DeprojectScreenToWorld(PlayerController, ScreenPos,
			TraceInput.TraceStart, TraceInput.TraceDirection))
		{
			continue;
		}
		OutTraceInputs.Add(TraceInput);
	}
	return OutTraceInputs.Num();
}

/*static*/
bool FITwinTracingHelper::GetRayToTraceFromScreenCenter(const UObject* WorldContextObject,
														FITwinRayTraceInput& OutTraceInput)
{
	TArray<FITwinRayTraceInput> TraceInputs;
	if (!GetRayTraceInputsFromScreenRatios(WorldContextObject, { { 0.5, 0.5 } }, TraceInputs))
	{
		if (GUsingNullRHI || GIsAutomationTesting)
		{
			// For unit test, add a default input.
			FITwinRayTraceInput TraceInput;
			TraceInputs.Add(TraceInput);
		}
		else
			return false;
	}
	if (ensure(TraceInputs.Num() == 1))
	{
		OutTraceInput = TraceInputs[0];
		return true;
	}
	else
	{
		return false;
	}
}

/*static*/
bool FITwinTracingHelper::IsValidAndVisibleImpact(FHitResult const& HitResult, ITwinElementID& ElementID)
{
	if (!HitResult.HasValidHitObjectHandle())
		return false;
	auto HitActor = HitResult.GetActor();
	if (!HitActor || HitActor->IsHidden())
		return false;
	AITwinIModel* HitIModel = Cast<AITwinIModel>(HitActor->GetOwner());
	if (HitIModel)
	{
		// Note: this function to get the Element ID is different (less efficient) than the one passed to
		// SetTriangleHitFilter in UITwinSceneMappingBuilder::OnTileMeshPrimitiveLoaded: that is because here the
		// Cesium function we use must determine the FCesiumFeatureIdSet from the hit MeshComponent, while in the other
		// case we already obtained it and stored it in the lambda capture.
		auto&& CalcElemID = [&HitResult, &ElementID/*out var!*/]() mutable
			{
				TMap<FString, FCesiumMetadataValue> const Table =
					UCesiumMetadataPickingBlueprintLibrary::GetPropertyTableValuesFromHit(
						HitResult, ITwinCesium::Metada::ELEMENT_FEATURE_ID_SLOT);
				FCesiumMetadataValue const* const ElemIdFound = Table.Find(ITwinCesium::Metada::ELEMENT_NAME);
				if (ElemIdFound != nullptr)
					ElementID = ITwinElementID(
						CesiumMetadataValueAccess::GetUnsignedInteger64(*ElemIdFound, ITwin::NOT_ELEMENT.value()));
				else
					ElementID = ITwin::NOT_ELEMENT;
				return ElementID;
			};
#if BE_IS_USING_BENTLEY_UNREAL
		// Invisible impacts were already filtered thanks to pCollisionMesh->SetTriangleHitFilter
		// (see UITwinSceneMappingBuilder::OnTileMeshPrimitiveLoaded),
		// but we need to determine the ElementID: we could store it in the HitResult somewhere in Unreal's
		// intersection code, but it means touching a lot of code because the low-level intersection functions pass
		// the 'out' parameters one by one (position, vertex index, face index, etc.), not as a single struct, so
		// adding another parameter is not trivial and could affect performance.
		ElementID = CalcElemID();
#else
		// Test if the picked location is visible
		if (!GetInternals(*HitIModel).IsVisibleAtPoint(CalcElemID, HitResult.ImpactPoint))
			return false;
#endif // !BE_IS_USING_BENTLEY_UNREAL
	}
	else // Test if the picked location is visible (mostly = !cut-out)
	{
#if BE_IS_USING_BENTLEY_UNREAL
		// For both Reality Data and Google tilesets, invisible impacts were already filtered thanks to
		// pCollisionMesh->SetTriangleHitFilter (see UITwinClipping3DTilesetHelper::OnTileMeshPrimitiveLoaded)
		// => nothing to do
#else
		AITwinRealityData* HitRealityData = Cast<AITwinRealityData>(HitActor->GetOwner());
		if (HitRealityData)
		{
			if (!HitRealityData->IsVisibleAtPoint(HitResult.ImpactPoint))
				return false;
		}
		else
		{
			AITwinGoogle3DTileset* HitGoogleTileset = Cast<AITwinGoogle3DTileset>(HitActor);
			if (HitGoogleTileset && !HitGoogleTileset->IsVisibleAtPoint(HitResult.ImpactPoint))
				return false;
		}
#endif // !BE_IS_USING_BENTLEY_UNREAL
	}
	return true;
}

ITwinElementID FITwinTracingHelper::VisitElementsUnderCursor(UWorld const* World,
	FVector2D& MousePosition, FVector& OutTraceStart, FVector& OutTraceEnd,
	std::function<void(FHitResult const&, ITwinElementID const&)>&& HitResultHandler,
	std::optional<uint32> const& MaxUniqueElementsHit /*= std::nullopt*/,
	std::optional<float> const& CustomTraceExtentInMeters /*= std::nullopt*/,
	std::optional<FVector2D> const& CustomMousePosition /*= std::nullopt*/)
{
	FITwinRayTraceInput TraceInput;
	if (!GetRayFromMousePosition(World, MousePosition, TraceInput, CustomMousePosition))
	{
		return ITwin::NOT_ELEMENT;
	}
	FVector::FReal const TraceExtentInMeters = static_cast<FVector::FReal>(
		CustomTraceExtentInMeters.value_or(1e6f)); // 1.000 km by default
	FVector::FReal const TraceExtent = TraceExtentInMeters * 100;
	FVector const TraceEnd = TraceInput.TraceStart + (TraceInput.TraceDirection * TraceExtent);

	bool const bHasHits = Impl->LineTraceMulti(World, TraceInput.TraceStart, TraceEnd);

	ITwinElementID FirstEltID = ITwin::NOT_ELEMENT;
	if (bHasHits)
	{
		std::unordered_set<ITwinElementID> DejaVu;
		for (auto&& HitResult : Impl->AllHits)
		{
			ITwinElementID ElementID = ITwin::NOT_ELEMENT;
			if (!IsValidAndVisibleImpact(HitResult, ElementID))
				continue;
			HitResultHandler(HitResult, ElementID);

			if (FirstEltID == ITwin::NOT_ELEMENT)
			{
				FirstEltID = ElementID;
				DejaVu.insert(ElementID);//ok even if ITwin::NOT_ELEMENT, to break the loop
			}
			if (!MaxUniqueElementsHit || (uint32)DejaVu.size() >= (*MaxUniqueElementsHit))
			{
				break; // avoid overflowing the logs, stop now
			}
		}
	}
	OutTraceStart = TraceInput.TraceStart;
	OutTraceEnd = TraceEnd;

	return FirstEltID;
}

bool FITwinTracingHelper::FindNearestImpact(FHitResult& OutHitResult, UWorld const* World,
	FVector const& TraceStart, FVector const& TraceEnd)
{
	if (!Impl->LineTraceMulti(World, TraceStart, TraceEnd))
	{
		return false;
	}
	for (auto&& HitResult : Impl->AllHits)
	{
		ITwinElementID ElementID = ITwin::NOT_ELEMENT;
		if (!IsValidAndVisibleImpact(HitResult, ElementID))
			continue;
		OutHitResult = HitResult;
		return true;
	}
	return false;
}

namespace
{
	bool IsPreciseHeightTileset(ACesium3DTileset const* Tileset)
	{
		return IsValid(Tileset) && (ITwin::IsGoogle3DTileset(Tileset)
			|| IsValid(Cast<AITwinRealityData>(Tileset->GetOwner()))
			|| IsValid(Cast<AITwinIModel>(Tileset->GetOwner())));
	}

	bool IsPreciseHeightTilesetVisible(ACesium3DTileset const* Tileset)
	{
		if (!IsPreciseHeightTileset(Tileset) || Tileset->IsHidden())
			return false;
		auto const* RealityData = Cast<AITwinRealityData>(Tileset->GetOwner());
		if (RealityData && RealityData->IsHidden())
			return false;
		auto const* IModel = Cast<AITwinIModel>(Tileset->GetOwner());
		return !IModel || !IModel->IsHidden();
	}

	struct FPreciseImpactRequest : TSharedFromThis<FPreciseImpactRequest>
	{
		static constexpr int32 MaxRefinementRounds = 8;
		static constexpr int32 MaxFailureLogs = 20;

		struct FHeightQuery
		{
			TWeakObjectPtr<ACesium3DTileset> Tileset;
			TWeakObjectPtr<ACesiumGeoreference> Georeference;
			TArray<int32> TraceIndices;
			TArray<FVector> Positions;
			TMap<int32, FHitResult> CollisionFallbacks;
			TSet<int32> PreciseHits;
			int32 Round = 0;
			bool bDone = false;
		};

		TWeakObjectPtr<UWorld const> World;
		TArray<FITwinTracingHelper::FTraceSegment> Traces;
		TArray<FHitResult> Hits;
		TArray<FHeightQuery> Queries;
		std::function<void(TArray<FHitResult>&&)> OnComplete;
		double NormalSampleOffset = 0.;
		int32 RemainingQueries = 0;
		int32 FailureCount = 0;
		bool bNormalRequest = false;
		bool bCompleted = false;

		void LogFailure(int32 TraceIndex, char const* Reason, int32 QueryIndex, double SampleZ = 0.)
		{
			++FailureCount;
			if (FailureCount > MaxFailureLogs || !Traces.IsValidIndex(TraceIndex) || !Queries.IsValidIndex(QueryIndex))
				return;
			FHeightQuery const& Query = Queries[QueryIndex];
			ACesium3DTileset const* Tileset = Query.Tileset.Get();
			char const* Source = !Tileset ? "unavailable"
				: ITwin::IsGoogle3DTileset(Tileset) ? "Google"
				: Cast<AITwinIModel>(Tileset->GetOwner()) ? "iModel"
				: Cast<AITwinRealityData>(Tileset->GetOwner()) ? "reality data" : "other";
			FVector const& Start = Traces[TraceIndex].Start;
			BE_LOGW("PreciseTracing", (bNormalRequest ? "normal" : "height") << " sample failed: "
				<< Reason << ", source=" << Source << ", index=" << TraceIndex << ", start_cm=("
				<< Start.X << ", " << Start.Y << ", " << Start.Z << "), sample_z_cm=" << SampleZ
				<< ", round=" << Query.Round);
		}

		void DeliverResults()
		{
			if (FailureCount > MaxFailureLogs)
				BE_LOGW("PreciseTracing", (bNormalRequest ? "normal" : "height") << " query: "
					<< (FailureCount - MaxFailureLogs) << " additional sample failure logs suppressed");
			if (!World.IsValid())
				Hits.Init(FHitResult(), Traces.Num());
			auto Complete = MoveTemp(OnComplete);
			Complete(MoveTemp(Hits));
		}

		void Complete()
		{
			if (bCompleted)
				return;
			if (World.IsValid())
			{
				for (auto const& Query : Queries)
				{
					if (!IsPreciseHeightTilesetVisible(Query.Tileset.Get()))
						continue;
					for (auto const& Fallback : Query.CollisionFallbacks)
					{
						int32 const TraceIndex = Fallback.Key;
						if (Query.PreciseHits.Contains(TraceIndex))
							continue;
						ITwinElementID ElementID = ITwin::NOT_ELEMENT;
						if (!FITwinTracingHelper::IsValidAndVisibleImpact(Fallback.Value, ElementID))
							continue;
						FHitResult& Hit = Hits[TraceIndex];
						if (Hit.bBlockingHit && Hit.Distance <= Fallback.Value.Distance)
							continue;
						Hit = Fallback.Value;
						if (Hit.Normal.Z < 0.)
							Hit.Normal = -Hit.Normal;
						if (Hit.ImpactNormal.Z < 0.)
							Hit.ImpactNormal = -Hit.ImpactNormal;
					}
				}
			}
			bCompleted = true;
			if (NormalSampleOffset <= 0. || !World.IsValid())
			{
				DeliverResults();
				return;
			}
			auto NormalRequest = MakeShared<FPreciseImpactRequest>();
			NormalRequest->World = World;
			NormalRequest->bNormalRequest = true;
			TArray<int32> NormalHitIndices;
			FVector const Offsets[] = {
				FVector(-NormalSampleOffset, 0., 0.), FVector(NormalSampleOffset, 0., 0.),
				FVector(0., -NormalSampleOffset, 0.), FVector(0., NormalSampleOffset, 0.) };
			for (auto const& Query : Queries)
			{
				FHeightQuery NormalQuery;
				NormalQuery.Tileset = Query.Tileset;
				NormalQuery.Georeference = Query.Georeference;
				for (int32 HitIndex = 0; HitIndex < Hits.Num(); ++HitIndex)
				{
					FHitResult& Hit = Hits[HitIndex];
					if (!Hit.bBlockingHit || Hit.GetComponent() || !Query.Tileset.IsValid()
						|| Hit.GetActor() != Query.Tileset.Get())
						continue;
					Hit.Normal = Hit.ImpactNormal = FVector::ZeroVector;
					NormalHitIndices.Add(HitIndex);
					for (FVector const& Offset : Offsets)
					{
						NormalQuery.TraceIndices.Add(NormalRequest->Traces.Num());
						NormalRequest->Traces.Add({ Traces[HitIndex].Start + Offset, Traces[HitIndex].End + Offset });
						NormalQuery.Positions.Add(Hit.ImpactPoint + Offset);
					}
				}
				if (!NormalQuery.TraceIndices.IsEmpty())
					NormalRequest->Queries.Add(MoveTemp(NormalQuery));
			}
			if (NormalHitIndices.IsEmpty())
			{
				DeliverResults();
				return;
			}
			NormalRequest->Hits.SetNum(NormalRequest->Traces.Num());
			NormalRequest->OnComplete = [Request = AsShared(), NormalHitIndices = MoveTemp(NormalHitIndices)](
				TArray<FHitResult>&& NormalHits)
				{
					for (int32 NormalIndex = 0; NormalIndex < NormalHitIndices.Num(); ++NormalIndex)
					{
						int32 const SampleStart = NormalIndex * 4;
						if (!NormalHits[SampleStart].bBlockingHit || !NormalHits[SampleStart + 1].bBlockingHit
							|| !NormalHits[SampleStart + 2].bBlockingHit || !NormalHits[SampleStart + 3].bBlockingHit)
							continue;
						FVector Normal = FVector::CrossProduct(
							NormalHits[SampleStart + 1].ImpactPoint - NormalHits[SampleStart].ImpactPoint,
							NormalHits[SampleStart + 3].ImpactPoint - NormalHits[SampleStart + 2].ImpactPoint).GetSafeNormal();
						if (Normal.ContainsNaN() || Normal.IsNearlyZero())
							continue;
						if (Normal.Z < 0.)
							Normal = -Normal;
						FHitResult& Hit = Request->Hits[NormalHitIndices[NormalIndex]];
						Hit.Normal = Hit.ImpactNormal = Normal;
					}
					Request->DeliverResults();
				};
			NormalRequest->Start();
		}

		void FinishQuery(int32 QueryIndex)
		{
			if (bCompleted || Queries[QueryIndex].bDone)
				return;
			Queries[QueryIndex].bDone = true;
			if (--RemainingQueries == 0)
				Complete();
		}

		void Sample(int32 QueryIndex)
		{
			FHeightQuery& Query = Queries[QueryIndex];
			ACesium3DTileset* Tileset = Query.Tileset.Get();
			ACesiumGeoreference* Georeference = Query.Georeference.Get();
			if (!World.IsValid() || !IsPreciseHeightTilesetVisible(Tileset) || !Georeference
				|| Tileset->ResolveGeoreference() != Georeference)
			{
				for (int32 TraceIndex : Query.TraceIndices)
					LogFailure(TraceIndex, "invalid query context before sampling", QueryIndex);
				FinishQuery(QueryIndex);
				return;
			}
			TArray<FVector> CartographicPositions;
			CartographicPositions.Reserve(Query.Positions.Num());
			for (FVector const& Position : Query.Positions)
			{
				CartographicPositions.Add(Georeference->TransformUnrealPositionToLongitudeLatitudeHeight(
					Tileset->GetActorTransform().InverseTransformPosition(Position)));
			}
			++Query.Round;
			Tileset->SampleHeightMostDetailed(CartographicPositions,
				FCesiumSampleHeightMostDetailedCallback::CreateLambda(
					[Request = AsShared(), QueryIndex](ACesium3DTileset*,
						TArray<FCesiumSampleHeightResult> const& Results, TArray<FString> const& Warnings)
					{
						Request->Receive(QueryIndex, Results, Warnings.Num());
					}));
		}

		void Receive(int32 QueryIndex, TArray<FCesiumSampleHeightResult> const& Results, int32 WarningCount)
		{
			FHeightQuery& Query = Queries[QueryIndex];
			if (bCompleted || Query.bDone)
				return;
			ACesium3DTileset* Tileset = Query.Tileset.Get();
			ACesiumGeoreference* Georeference = Query.Georeference.Get();
			if (!World.IsValid() || !IsPreciseHeightTilesetVisible(Tileset) || !Georeference
				|| Tileset->ResolveGeoreference() != Georeference || Results.Num() != Query.TraceIndices.Num())
			{
				for (int32 TraceIndex : Query.TraceIndices)
					LogFailure(TraceIndex, "invalid query context or result count", QueryIndex);
				FinishQuery(QueryIndex);
				return;
			}
			TArray<int32> NextIndices;
			TArray<FVector> NextPositions;
			bool bReportedWarnings = false;
			for (int32 SampleIndex = 0; SampleIndex < Results.Num(); ++SampleIndex)
			{
				int32 const TraceIndex = Query.TraceIndices[SampleIndex];
				FCesiumSampleHeightResult const& Result = Results[SampleIndex];
				if (!Result.SampleSuccess || Result.LongitudeLatitudeHeight.ContainsNaN())
				{
					LogFailure(TraceIndex, !Result.SampleSuccess ? "Cesium sample unsuccessful" : "non-finite sample",
						QueryIndex);
					if (!Result.SampleSuccess && WarningCount > 0 && !bReportedWarnings && FailureCount <= MaxFailureLogs)
					{
						BE_LOGW("PreciseTracing", "Cesium returned " << WarningCount
							<< " warning(s) for this batch; warning text omitted");
						bReportedWarnings = true;
					}
					continue;
				}
				FVector const Surface = Tileset->GetActorTransform().TransformPosition(
					Georeference->TransformLongitudeLatitudeHeightPositionToUnreal(Result.LongitudeLatitudeHeight));
				if (Surface.ContainsNaN())
				{
					LogFailure(TraceIndex, "non-finite world position", QueryIndex);
					continue;
				}
				auto const& Trace = Traces[TraceIndex];
				FVector const Position(Trace.Start.X, Trace.Start.Y, Surface.Z);
				if (!FMath::IsNearlyEqual(Surface.X, Position.X, UE_KINDA_SMALL_NUMBER)
					|| !FMath::IsNearlyEqual(Surface.Y, Position.Y, UE_KINDA_SMALL_NUMBER))
				{
					if (Query.Round < MaxRefinementRounds)
					{
						NextIndices.Add(TraceIndex);
						NextPositions.Add(Position);
					}
					else
						LogFailure(TraceIndex, "world XY refinement did not converge", QueryIndex, Surface.Z);
					continue;
				}
				if (Position.Z > Trace.Start.Z || Position.Z < Trace.End.Z)
				{
					LogFailure(TraceIndex, "sample outside trace segment", QueryIndex, Position.Z);
					continue;
				}
				if (auto* GoogleTileset = Cast<AITwinGoogle3DTileset>(Tileset))
					if (!GoogleTileset->IsVisibleAtPoint(Position))
					{
						LogFailure(TraceIndex, "Google sample hidden or clipped", QueryIndex, Position.Z);
						continue;
					}
				if (auto* RealityData = Cast<AITwinRealityData>(Tileset->GetOwner()))
					if (!RealityData->IsVisibleAtPoint(Position))
					{
						LogFailure(TraceIndex, "reality-data sample hidden or clipped", QueryIndex, Position.Z);
						continue;
					}
				if (auto* IModel = Cast<AITwinIModel>(Tileset->GetOwner()))
					if (!GetInternals(*IModel).IsVisibleAtPoint(ITwin::NOT_ELEMENT, Position))
					{
						LogFailure(TraceIndex, "iModel sample clipped", QueryIndex, Position.Z);
						continue;
					}
				Query.PreciseHits.Add(TraceIndex);
				FHitResult& Hit = Hits[TraceIndex];
				double const Distance = Trace.Start.Z - Position.Z;
				if (Hit.bBlockingHit && Hit.Distance <= Distance)
					continue;
				Hit = FHitResult(Tileset, nullptr, Position, FVector::UpVector);
				Hit.bBlockingHit = true;
				Hit.Location = Hit.ImpactPoint = Position;
				Hit.Normal = Hit.ImpactNormal = FVector::UpVector;
				Hit.TraceStart = Trace.Start;
				Hit.TraceEnd = Trace.End;
				Hit.Distance = Distance;
				Hit.Time = Distance / (Trace.Start.Z - Trace.End.Z);
			}
			Query.TraceIndices = MoveTemp(NextIndices);
			Query.Positions = MoveTemp(NextPositions);
			if (Query.TraceIndices.IsEmpty())
				FinishQuery(QueryIndex);
			else
				Sample(QueryIndex);
		}

		void Start()
		{
			RemainingQueries = Queries.Num();
			if (RemainingQueries == 0)
			{
				Complete();
				return;
			}
			for (int32 QueryIndex = 0; QueryIndex < Queries.Num(); ++QueryIndex)
			{
				if (Queries[QueryIndex].TraceIndices.IsEmpty())
					FinishQuery(QueryIndex);
				else
					Sample(QueryIndex);
			}
			if (!bCompleted)
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Request = AsShared()](float)
					{
						if (Request->bCompleted)
							return false;
						if (!Request->World.IsValid())
							Request->Hits.Init(FHitResult(), Request->Traces.Num());
						for (int32 QueryIndex = 0; QueryIndex < Request->Queries.Num(); ++QueryIndex)
						{
							auto const& Query = Request->Queries[QueryIndex];
							if (!Request->World.IsValid() || !Query.Tileset.IsValid() || !Query.Georeference.IsValid()
								|| !IsPreciseHeightTilesetVisible(Query.Tileset.Get()))
								Request->FinishQuery(QueryIndex);
						}
						return !Request->bCompleted;
					}));
		}
	};
}

void FITwinTracingHelper::FindNearestImpactPrecise(UWorld const* World,
	FVector const& TraceStart, FVector const& TraceEnd, std::function<void(FHitResult const&)>&& OnComplete,
	double NormalSampleOffset)
{
	if (!OnComplete)
		return;
	FindNearestImpactsPrecise(World, { { TraceStart, TraceEnd } },
		[OnComplete = MoveTemp(OnComplete)](TArray<FHitResult>&& Hits)
		{
			OnComplete(Hits[0]);
		}, NormalSampleOffset);
}

void FITwinTracingHelper::FindNearestImpactsPrecise(UWorld const* World,
	TArray<FTraceSegment> const& Traces, std::function<void(TArray<FHitResult>&&)>&& OnComplete,
	double NormalSampleOffset)
{
	check(IsInGameThread());
	if (!OnComplete)
		return;
	auto Request = MakeShared<FPreciseImpactRequest>();
	Request->World = World;
	Request->Traces = Traces;
	Request->Hits.SetNum(Traces.Num());
	Request->OnComplete = MoveTemp(OnComplete);
	Request->NormalSampleOffset = FMath::IsFinite(NormalSampleOffset) && NormalSampleOffset > 0.
		? NormalSampleOffset : 0.;
	TArray<ACesium3DTileset*> Tilesets;
	if (IsValid(World))
	{
		for (TActorIterator<ACesium3DTileset> TilesetIt(World); TilesetIt; ++TilesetIt)
			if (IsPreciseHeightTileset(*TilesetIt))
				Tilesets.Add(*TilesetIt);
	}
	for (ACesium3DTileset* Tileset : Tilesets)
	{
		if (!IsPreciseHeightTilesetVisible(Tileset)
			|| Impl->QueryParams.GetIgnoredSourceObjects().Contains(Tileset->GetUniqueID())
			|| (Tileset->GetOwner()
				&& Impl->QueryParams.GetIgnoredSourceObjects().Contains(Tileset->GetOwner()->GetUniqueID())))
			continue;
		TArray<UPrimitiveComponent*> Components;
		Tileset->GetComponents(Components);
		bool const bHasIgnoredComponent = Components.ContainsByPredicate([this](UPrimitiveComponent* Component)
			{
				return Impl->QueryParams.GetIgnoredComponents().Contains(Component->GetUniqueID());
			});
		if (bHasIgnoredComponent)
			continue;
		ACesiumGeoreference* Georeference = Tileset->ResolveGeoreference();
		if (!IsValid(Georeference))
			continue;
		auto& Query = Request->Queries.AddDefaulted_GetRef();
		Query.Tileset = Tileset;
		Query.Georeference = Georeference;
	}
	for (int32 TraceIndex = 0; TraceIndex < Traces.Num(); ++TraceIndex)
	{
		auto const& Trace = Traces[TraceIndex];
		if (!IsValid(World) || Trace.Start.ContainsNaN() || Trace.End.ContainsNaN() || Trace.Start == Trace.End)
			continue;
		bool const bHeightQuery = Trace.Start.X == Trace.End.X && Trace.Start.Y == Trace.End.Y
			&& Trace.Start.Z > Trace.End.Z;
		FVector QueryPosition = Trace.Start;
		bool bHasHeightSeed = false;
		if (Impl->LineTraceMulti(World, Trace.Start, Trace.End))
		{
			for (auto const& Hit : Impl->AllHits)
			{
				ITwinElementID ElementID = ITwin::NOT_ELEMENT;
				if (!IsValidAndVisibleImpact(Hit, ElementID))
					continue;
				if (bHeightQuery && IsPreciseHeightTileset(Cast<ACesium3DTileset>(Hit.GetActor())))
				{
					if (!bHasHeightSeed)
						QueryPosition.Z = Hit.ImpactPoint.Z;
					bHasHeightSeed = true;
					if (auto* Query = Request->Queries.FindByPredicate([&Hit](auto const& Candidate)
						{
							return Candidate.Tileset.Get() == Hit.GetActor();
						}))
					{
						FHitResult* ExistingFallback = Query->CollisionFallbacks.Find(TraceIndex);
						if (!ExistingFallback || Hit.Distance < ExistingFallback->Distance)
							Query->CollisionFallbacks.Add(TraceIndex, Hit);
					}
				}
				else if (!Request->Hits[TraceIndex].bBlockingHit)
					Request->Hits[TraceIndex] = Hit;
			}
		}
		if (!bHeightQuery)
			continue;
		for (auto& Query : Request->Queries)
		{
			Query.TraceIndices.Add(TraceIndex);
			Query.Positions.Add(QueryPosition);
		}
	}
	Request->Start();
}

bool FITwinTracingHelper::FindNearestImpactFromMousePos(FHitResult& OutHitResult, UWorld const* World,
	std::optional<float> const& CustomTraceExtentInMeters /*= std::nullopt*/)
{
	FITwinRayTraceInput TraceInput;
	FVector2D MousePosition = FVector2D::ZeroVector;
	if (!GetRayFromMousePosition(World, MousePosition, TraceInput))
	{
		return false;
	}

	FVector const TraceStart = TraceInput.TraceStart;
	FVector const TraceDirection = TraceInput.TraceDirection;

	FVector::FReal const TraceExtentInMeters = static_cast<FVector::FReal>(
		CustomTraceExtentInMeters.value_or(1e6f)); // 1.000 km by default
	FVector::FReal const TraceExtent = TraceExtentInMeters * 100; // Unreal units are centimeters

	FVector const TraceEnd = TraceStart + TraceDirection * TraceExtent;

	return FindNearestImpact(OutHitResult, World, TraceStart, TraceEnd);
}
