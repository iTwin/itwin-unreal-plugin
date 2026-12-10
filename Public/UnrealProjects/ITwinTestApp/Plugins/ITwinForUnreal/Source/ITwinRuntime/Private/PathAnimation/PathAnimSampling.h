/*--------------------------------------------------------------------------------------+
|
|     $Source: PathAnimSampling.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <Components/SplineComponent.h>

class AITwinSplineHelper;

namespace AdvViz::SDK { class RefID; }

namespace PathAnimHelpers
{
struct FPathSample
{
	FVector Position;
	FVector Direction;
	FVector Right;
};

// Per-bake cache: each distinct sampling step retains its own original sample grid.
struct FSampledSpline
{
	float SamplingStep;
	float Length;
	TArray<FPathSample> Samples;
};

AITwinSplineHelper* FindAnimationSpline(UWorld* World, const AdvViz::SDK::RefID& SplineId);
bool HasCurvedIntervals(const USplineComponent* Spline);
float SampleSpline(const FSplineCurves& Curves, const FTransform& ComponentToWorld,
	float SamplingStep, const FVector* DefaultUp, TArray<FPathSample>& OutSamples);
// Cache is scoped to one unchanged spline and invalidated between bakes.
const FSampledSpline& GetOrSampleSpline(const USplineComponent& Spline, float SamplingStep,
	TArray<FSampledSpline>& SampleCache);
float ResampleLane(const TArray<FPathSample>& Samples, float SamplingStep, float SplineLength,
	float FrameStep, float Offset, TArray<FPathSample>& OutFrames);
bool IsValidSpline(const FSplineCurves& Curves);
// A null world produces ungrounded frames for the asynchronous precise ground pass.
void PrecomputeKeyFrames(UWorld* World, const TArray<FPathSample>& Samples, float SamplingStep,
	float SplineLength, float Offset, TArray<FTransform>& OutTransforms, float& OutTotalLength);
}
