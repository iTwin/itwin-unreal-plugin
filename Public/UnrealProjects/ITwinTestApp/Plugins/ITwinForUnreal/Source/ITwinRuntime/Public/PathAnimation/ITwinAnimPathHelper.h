/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinAnimPathHelper.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#pragma once

#include <Containers/Array.h>
#include <Containers/Map.h>
#include <GameFramework/Actor.h>
#include <Misc/EnumRange.h>
#include <Templates/PimplPtr.h>
#include <Templates/Function.h>
#include <Spline/ITwinSplineHelper.h>
#include <UObject/StrongObjectPtrTemplates.h>

#include <ITwinRuntime/Private/Compil/BeforeNonUnrealIncludes.h>
#   include <SDK/Core/Visualization/PathAnimation.h>
#include <ITwinRuntime/Private/Compil/AfterNonUnrealIncludes.h>

#include <Components/SplineComponent.h>

#include <memory>
#include <optional>
#include <atomic>

#include "ITwinAnimPathHelper.generated.h"

class AITwinPopulation;
class AITwinPathAnimTool;
class AITwinSplineHelper;
class UBakedAnimKeyFrames;

namespace AdvViz::SDK
{
	class RefID;
}

struct FAnimPathLaneData
{
	float LaneSpeed = 0.f;
	float LaneOffset = 0.f;
	TArray<FTransform> OutTransforms;
	TArray<bool> OutGroundFallbacks;
	float OutLength = 0.f;
};

struct FAnimPathRebakeData
{
	TWeakObjectPtr<UITwinAnimPathHelper> PathHelper;
	// Pins the world only for the lifetime of the asynchronous bake job. The worker
	// uses it for scene height queries, and cancellation releases it as soon as the
	// worker and its completion callback finish.
	TStrongObjectPtr<UWorld> World;
	FSplineCurves SplineCurves;
	FTransform ComponentToWorld;
	bool bClosedLoop = false;
	bool bHasCurvedIntervals = false;
	TArray<FAnimPathLaneData> LanesData;
	uint64 Version;
	std::atomic<bool> bCancelled = false;
};

enum class EAnimPathUpdateStatus : uint8
{
	Idle,
	//Pending,
	Running,
	//Done,
};

struct FAnimPathUpdateState
{
	bool IsReady() const { return !bNeedRebake && !bNeedRepopulate; }
	bool UpdateInProgress() const { return Status == EAnimPathUpdateStatus::Running; }
	void RequestUpdate(bool InNeedRebake, bool InNeedRepopulate, float RequestTime)
	{
		if (!InNeedRebake && !InNeedRepopulate)
			return;
		LastUpdateRequestTime = RequestTime;
		if (InNeedRebake)
		{
			bNeedRebake = true;
			LatestBakingVersion++;
		}
		if (InNeedRepopulate)
		{
			bNeedRepopulate = true;
			LatestPopulationVersion++;
		}
	}
	uint64 GetLatestBakingVersion() const { return LatestBakingVersion; }
	uint64 GetLatestPopulationVersion() const { return LatestPopulationVersion;	}
	bool ShouldStartUpdate(float CurrentTime) const
	{
		return !IsReady() && !UpdateInProgress() &&
				(bFirstUpdate
				|| (LastUpdateRequestTime >= 0.f 
				&& CurrentTime - LastUpdateRequestTime > FAnimPathUpdateState::UpdateDelay));
	}
	bool NeedsRebake() const { return bNeedRebake; }
	bool NeedsRepopulate() const { return bNeedRepopulate; }

	void MarkUpdateStarted()
	{
		bFirstUpdate = false;
		LastUpdateRequestTime = -1.f;
		Status = EAnimPathUpdateStatus::Running;
	}
	void MarkRebakeDone() { bNeedRebake = false; }
	void MarkRepopulateDone() { bNeedRepopulate = false; }
	void SetIdle() { Status = EAnimPathUpdateStatus::Idle; }

private:
	bool bNeedRebake = true;
	bool bNeedRepopulate = true;
	uint64 LatestBakingVersion = 0;
	uint64 LatestPopulationVersion = 0;
	EAnimPathUpdateStatus Status = EAnimPathUpdateStatus::Idle;
	bool bFirstUpdate = true;
	float LastUpdateRequestTime = -1.f;
	static float UpdateDelay; // seconds to wait before starting update after request (in case user continues editing)
};

// Animation path type, should be in the same order same as in
// ITwinStudioApp\carrot\frontend\components\Toolbar\tools\PathAnimTool.tsx
UENUM(BlueprintType)
enum class EITwinAnimPathType : uint8
{
	Object,
	Crowd,
	Traffic,

	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EITwinAnimPathType, EITwinAnimPathType::Count);

UENUM(BlueprintType)
enum class EITwinAnimPathRepeatMode : uint8
{
	None,
	Loop,
	PingPong,

	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EITwinAnimPathRepeatMode, EITwinAnimPathRepeatMode::Count);


UCLASS()
class ITWINRUNTIME_API UITwinAnimPathHelper : public UObject
{
	GENERATED_BODY()

public:
	virtual ~UITwinAnimPathHelper() = default;
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	TWeakObjectPtr<AITwinSplineHelper> SplineHelper;
	TSet<TWeakObjectPtr<AITwinPopulation> > Populations;

protected:
	struct FImpl;
	TPimplPtr<FImpl> Impl;

public:
	void Init(AITwinSplineHelper* InSplineHelper, AdvViz::SDK::IAnimationPathInfoPtr InPathProp);

	AdvViz::SDK::RefID GetPathRefID() const;
	AdvViz::SDK::RefID GetSplineRefID() const;
	//AdvViz::SDK::RefID GetInstanceGroupRefID() const;

	// Update associated spline with current parameter values
	virtual void UpdateSpline();

	virtual bool CanHaveMultipleObjects() const { return false; }

	void BakeAnimation(); // obsolete baking in game thread, see BakeAnimationAsyncData() for new async baking

	UBakedAnimKeyFrames* GetBakedFrames(int laneIdx = 0);
	FTransform GetStartTransform(int laneIdx, bool bNeedAlignmentFix) const;
	FAnimPathUpdateState& GetUpdateState();
	bool IsReady() const;
	float GetLaneLength(int laneIdx) const;
	float GetSplineLength() const;
	float GetBakedSplineLength() const;
	// Total number of lanes in both directions.
	int GetFullLaneCount() const { return IsOneWay() ? GetLaneCount() : GetLaneCount() * 2; }
	float GetRoadWidth() const { return GetFullLaneCount() * GetLaneWidth() + (IsOneWay() ? 0 : GetSeparatorWidth()); }

	// Parameters common to all path animation types (object, crowd, traffic)

	// Return paths of the 3D objects associated to this animation path, if any
	const TArray<FString>& Get3DObjectPaths() const;
	// Return full description (server id + name + path) of the 3D objects associated to this animation path, if any
	void Get3DObjects(TArray<FString>& Assets) const;
	// Set full description of the 3D objects associated to this animation path
	void Set3DObjects(const TArray<FString>& Assets);
	// Set only paths of the 3D objects associated to this animation path
	void Set3DObjectsFromProps();
	FString GetRandomObjectPath() const;

	bool IsPaused() const;
	void SetPaused(bool bInIsPaused);

	bool IsVisible() const;
	void SetVisible(bool bInIsVisible);

	// Direction of the animation along the spline. If true, animation will go from end to start of the spline instead of from start to end.
	// Note: in the context of traffic animation paths, inverse direction is interpreted as left-hand traffic.
	bool HasInvDirection() const;
	void SetInvDirection(bool bInInvDirection);

	bool IsLoop() const;
	void SetIsLoop(bool bInIsLoop);

	// Other parameters that may not be relevant for all path animation types

	virtual float GetSpeed() const { return 0.f; }
	virtual void SetSpeed(float /*InSpeed*/) {}

	virtual float GetDelay() const { return 0.f; }
	virtual void SetDelay(float /*InDelay*/) {}

	virtual EITwinAnimPathRepeatMode GetRepeatMode() const { return EITwinAnimPathRepeatMode::Loop; }
	virtual void SetRepeatMode(EITwinAnimPathRepeatMode /*InRepeatMode*/) {}

	virtual bool IsOneWay() const { return true; }
	virtual void SetOneWay(bool /*bInOneWay*/) {}

	virtual int GetLaneCount() const { return 1; }
	virtual void SetLaneCount(int /*InLaneCount*/) {}
	
	virtual float GetLaneWidth() const { return 0.f; }
	virtual void SetLaneWidth(float /*InLaneWidth*/) {}
	
	virtual float GetDensity() const { return 0.f; }
	virtual void SetDensity(float /*InDensity*/) {}

	virtual float GetSeparatorWidth() const { return 0.f; }
	virtual void SetSeparatorWidth(float /*InSeparatorWidth*/) {}

	virtual float GetMinSpeed() const { return GetSpeed(); }
	virtual void SetMinSpeed(float /*InMinSpeed*/) {}
	
	virtual float GetMaxSpeed() const { return GetSpeed(); }
	virtual void SetMaxSpeed(float /*InMaxSpeed*/) {}

	// Actual speed applied to the given lane
	virtual float GetLaneSpeed(int /*laneIdx*/) const { return GetSpeed(); }
	// Actual density used for the given lane
	virtual float GetLaneDensity(int /*laneIdx*/) const { return GetDensity(); }
	// Offset to apply to the lane compared to the center of the spline. When placing vehicles,
	// variation can be added to avoid having all lanes perfectly aligned, which would look unnatural.
	virtual float GetLaneOffset(int /*laneIdx*/, bool /*bAddRandomVariation*/) const { return 0.f; } 
	// Whether the lane at the specified index is allowed to have trucks (traffic only).
	virtual bool IsSlowLane(int /*laneIdx*/) const { return true; }
	// Whether the lane at the specified index is in the opposite direction of the spline.
	virtual bool IsInvDirLane(int /*laneIdx*/) const { return HasInvDirection(); }
	// Minimum allowed distance between objects
	virtual float GetMinInterObjectDistance(int /*laneIdx*/, bool /*bDrive*/ = false) const { return 0.f; }

private:
	friend class AITwinPathAnimTool;
	/// Prepare lanes on a worker, query ground on the game thread, and complete on the game thread
	/// after all lane results are ready. Completion may return stale data; the caller checks Version.
	static void BakeAnimationAsyncData(std::shared_ptr<FAnimPathRebakeData> Data, TFunction<void()> OnComplete);
	void SetAsyncBakingData(const std::shared_ptr<FAnimPathRebakeData>& Data);
	void ClearAsyncBakingData(const std::shared_ptr<FAnimPathRebakeData>& Data);
	void CancelAsyncBaking();
	void FinalizeAsyncBaking(const TArray<FAnimPathLaneData>& LanesData);
};

UCLASS()
class UITwinObjectAnimPathHelper : public UITwinAnimPathHelper
{
	GENERATED_BODY()
public:
	float GetSpeed() const override;
	void SetSpeed(float InSpeed) override;

	float GetDelay() const override;
	void SetDelay(float InDelay) override;

	EITwinAnimPathRepeatMode GetRepeatMode() const override;
	void SetRepeatMode(EITwinAnimPathRepeatMode InRepeatMode) override;
};

UCLASS()
class UITwinCrowdAnimPathHelper : public UITwinAnimPathHelper
{
	GENERATED_BODY()
public:
	bool CanHaveMultipleObjects() const override { return true; }

	virtual float GetSpeed() const override;

	bool IsOneWay() const override;
	void SetOneWay(bool bInOneWay) override;

	// Number of lanes in one direction and corresponds to the value specified in UI.
	int GetLaneCount() const override;
	void SetLaneCount(int InLaneCount) override;

	float GetLaneWidth() const override;
	void SetLaneWidth(float InLaneWidth) override;

	float GetDensity() const override;
	void SetDensity(float InDensity) override;

	virtual void UpdateSpline() override;

	// TODO: use alternating lanes for characters as in LRT?	

	float GetLaneOffset(int laneIdx, bool bAddRandomVariation) const override;
	bool IsSlowLane(int laneIdx) const override;
	bool IsInvDirLane(int laneIdx) const override;
	virtual float GetMinInterObjectDistance(int /*laneIdx*/, bool /*bDrive*/ = false) const override { return 50.f; }

	// Index of the first opposite direction lane. Currently we can only have same number of lanes in each direction.
	int GetFirstRightLaneIndex() const { return GetLaneCount(); }
};

UCLASS()
class UITwinTrafficAnimPathHelper : public UITwinCrowdAnimPathHelper
{
	GENERATED_BODY()
public:
	float GetSeparatorWidth() const override;
	void SetSeparatorWidth(float InSeparatorWidth) override;

	float GetSpeed() const override;
	void SetSpeed(float InSpeed) override;

	float GetMinSpeed() const override;
	void SetMinSpeed(float InSpeed) override;

	float GetMaxSpeed() const override;
	void SetMaxSpeed(float InSpeed) override;

	float GetLaneSpeed(int laneIdx) const override;
	float GetLaneDensity(int laneIdx) const override;

	float GetMinInterObjectDistance(int laneIdx, bool bDrive = false) const override;
};
