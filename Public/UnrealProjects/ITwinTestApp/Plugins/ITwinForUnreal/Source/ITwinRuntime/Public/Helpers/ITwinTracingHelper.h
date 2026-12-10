/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinTracingHelper.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include "CoreMinimal.h"
#include <Engine/HitResult.h>

#include <ITwinElementID.h>

#include <functional>
#include <optional>

class AITwinIModel;
class UPrimitiveComponent;

struct FITwinRayTraceInput
{
	FVector TraceStart = FVector::ZeroVector;
	FVector TraceDirection = FVector::XAxisVector;
	//std::optional<float> TraceExtentInMeters;
};

/// Helper to trace a ray in the scene, and collecting information on the impacted iTwin element.
class ITWINRUNTIME_API FITwinTracingHelper
{
public:
	/// Computes tracing start and direction from current mouse position (or a custom one, if
	/// CustomMousePosition is provided).
	static bool GetRayFromMousePosition(UWorld const* World,
		FVector2D& OutMousePosition,
		FITwinRayTraceInput& OutTraceInput,
		std::optional<FVector2D> const& CustomMousePosition = std::nullopt);

	/// Computes the start and direction of a ray trace for a given set of ratios on screen.
	/// For each ratio, the ray is computed from the corresponding position on screen. The function returns
	/// the number of successfully computed rays.
	/// A ratio of (0.5, 0.5) corresponds to the center of the screen, (0, 0) to the top left corner, and
	// (1, 1) to the bottom right corner.
	static int32 GetRayTraceInputsFromScreenRatios(const UObject* WorldContextObject,
		TArray<FVector2d> const& InScreenRatios,
		TArray<FITwinRayTraceInput>& OutTraceInputs);

	/// Computes the start and direction of a ray trace from the center of the screen.
	static bool GetRayToTraceFromScreenCenter(const UObject* WorldContextObject,
		FITwinRayTraceInput& OutTraceInput);

	static bool IsValidAndVisibleImpact(FHitResult const& HitResult, ITwinElementID& EltID);

	FITwinTracingHelper();

	/// Add actors to ignore in intersection tests.
	void AddIgnoredActors(const TArray<AActor*>& ActorsToIgnore);
	void AddIgnoredActors(const TArray<const AActor*>& ActorsToIgnore);

	/// Add components to ignore in intersection tests.
	void AddIgnoredComponents(const TArray<UPrimitiveComponent*>& ComponentsToIgnore);

	ITwinElementID VisitElementsUnderCursor(UWorld const* World,
		FVector2D& OutMousePosition, FVector& OutTraceStart, FVector& OutTraceEnd,
		std::function<void(FHitResult const&, ITwinElementID const&)>&& HitResultHandler,
		std::optional<uint32> const& MaxUniqueElementsHit = std::nullopt,
		std::optional<float> const& CustomTraceExtentInMeters = std::nullopt,
		std::optional<FVector2D> const& CustomMousePosition = std::nullopt);

	/// Find the nearest impact located on the segment defined by a start position, a direction and a length,
	/// filtering out objects and/or iTwin elements currently invisible (or that should be explicitely ignored).
	bool FindNearestImpact(FHitResult& OutHitResult, UWorld const* World,
		FVector const& TraceStart, FVector const& TraceEnd);
		
	//! Find the nearest impact from the current mouse position.
	bool FindNearestImpactFromMousePos(FHitResult& OutHitResult, UWorld const* World,
		std::optional<float> const& CustomTraceExtentInMeters = std::nullopt);

	struct FTraceSegment
	{
		FVector Start;
		FVector End;
	};

	/// Asynchronous height-only refinement for downward world-Z traces. Queries visible, non-ignored
	/// iModel, Google and mesh-based reality-data tilesets at their most detailed LOD, even when tiles are off camera
	/// view or unloaded, and compares their heights with ordinary collision hits on other geometry.
	/// Sampled hits preserve world X/Y. NormalSampleOffset > 0 requests an approximate world-space normal
	/// from four neighboring samples at +/- NormalSampleOffset centimeters along world X/Y, on the same
	/// tileset as the winning hit. Zero disables normal sampling and retains the default up normal.
	/// Failed normal estimates return zero Normal/ImpactNormal without invalidating the hit position.
	/// Validated loaded tileset collision is retained when precise sampling for that tileset fails.
	/// A successful precise sample replaces collision from the same tileset regardless of relative height.
	/// Downward-facing fallback normals are flipped upward; other collision normals are unchanged.
	/// Collision fallback remains dependent on loaded LOD. Non-positive or non-finite offsets disable estimation.
	void FindNearestImpactPrecise(UWorld const* World, FVector const& TraceStart, FVector const& TraceEnd,
		std::function<void(FHitResult const&)>&& OnComplete, double NormalSampleOffset = 0.);

	/// Batched form of FindNearestImpactPrecise, issuing one height query per tileset per refinement round.
	/// Results have the same order and size as Traces. Invalid worlds/traces produce empty hits.
	void FindNearestImpactsPrecise(UWorld const* World, TArray<FTraceSegment> const& Traces,
		std::function<void(TArray<FHitResult>&&)>&& OnComplete, double NormalSampleOffset = 0.);

private:
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
