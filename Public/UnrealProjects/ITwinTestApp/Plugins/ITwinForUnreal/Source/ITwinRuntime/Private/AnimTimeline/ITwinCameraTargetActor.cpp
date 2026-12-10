/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinCameraTargetActor.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include <AnimTimeline/ITwinCameraTargetActor.h>
#include <AnimTimeline/ITwinTimelineActor.h>
#include <Population/ITwinPopulation.h>

#include <CineCameraActor.h>
#include <Engine/World.h>
#include <GameFramework/Pawn.h>

#include <ITwinRuntime/Private/Compil/BeforeNonUnrealIncludes.h>
#	include "SDK/Core/Tools/Log.h"
#include <ITwinRuntime/Private/Compil/AfterNonUnrealIncludes.h>


FVector ITwinLookAt::GetLookatLocation(FCameraLookatTrackingSettings const& Settings)
{
	if (AActor* ActorToTrack = Settings.ActorToTrack.Get())
	{
		FTransform const BaseTransform = ActorToTrack->GetActorTransform();
		return BaseTransform.TransformPosition(Settings.RelativeOffset);
	}
	return Settings.RelativeOffset;
}

FRotator ITwinLookAt::ComputeLookAtRotation(FCameraLookatTrackingSettings& Settings,
	FVector const& ViewLocation, FRotator const& CurrentRotation,
	float DeltaTime, bool bResetInterpolation)
{
	FVector const LookatLoc = GetLookatLocation(Settings);
	FVector const ToLookat = LookatLoc - ViewLocation;
	if (ToLookat.IsNearlyZero())
		return CurrentRotation;

	FRotator FinalRot =
		bResetInterpolation
		? ToLookat.Rotation()
		: FMath::RInterpTo(Settings.LastLookatTrackingRotation, ToLookat.Rotation(),
						   DeltaTime, Settings.LookAtTrackingInterpSpeed);

	if (Settings.bAllowRoll)
		FinalRot.Roll = CurrentRotation.Roll;

	Settings.LastLookatTrackingRotation = FinalRot;
	return FinalRot;
}


AITwinCameraTargetActor::AITwinCameraTargetActor()
{
	PrimaryActorTick.bCanEverTick = true;
	// Must run before the camera reads our transform.
	PrimaryActorTick.TickGroup = TG_PrePhysics;

	// A bare AActor has no RootComponent: SetActorTransform() would be a silent no-op and
	// GetActorLocation() would always return the world origin.
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	// USceneComponent defaults to Static mobility, which cannot be moved at runtime.
	Root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Root);

	SetActorHiddenInGame(true);
	SetActorEnableCollision(false);
}

AITwinCameraTargetActor* AITwinCameraTargetActor::Spawn(AITwinPopulation& InPopulation,
	int32 InstanceIndex, ACineCameraActor* CameraToDrive)
{
	return SpawnImpl(InPopulation.GetWorld(), CameraToDrive,
		[&](AITwinCameraTargetActor& Proxy) { Proxy.SetTarget(InPopulation, InstanceIndex); });
}

AITwinCameraTargetActor* AITwinCameraTargetActor::Spawn(UWorld* World, FVector const& WorldPosition,
	ACineCameraActor* CameraToDrive)
{
	return SpawnImpl(World, CameraToDrive,
		[&](AITwinCameraTargetActor& Proxy) { Proxy.SetFixedWorldTarget(WorldPosition); });
}

AITwinCameraTargetActor* AITwinCameraTargetActor::SpawnImpl(UWorld* World,
	ACineCameraActor* CameraToDrive, TFunctionRef<void(AITwinCameraTargetActor&)> InitTarget)
{
	if (!World)
		return nullptr;

	FActorSpawnParameters SpawnInfo;
	SpawnInfo.ObjectFlags |= RF_Transient; // runtime-only helper, never saved with the level
	auto* Proxy = World->SpawnActor<AITwinCameraTargetActor>(SpawnInfo);
	if (!Proxy)
		return nullptr;

	InitTarget(*Proxy);
	Proxy->CameraToDrive = CameraToDrive;
	if (CameraToDrive)
		CameraToDrive->AddTickPrerequisiteActor(Proxy);
	return Proxy;
}

void AITwinCameraTargetActor::SetTarget(AITwinPopulation& InPopulation, int32 InstanceIndex)
{
	// Path-animated instances are written to the ISM component by AITwinPopulation::Tick
	// (FITwinPopulationWithPathExt::UpdatePopulationInstances flushes the pending transforms
	// there). Both actors tick in TG_PrePhysics, where the order is otherwise undefined, so we
	// would read a one-frame-stale transform - which the camera then inherits.
	if (AITwinPopulation* PrevPop = Population.Get(); PrevPop && PrevPop != &InPopulation)
		RemoveTickPrerequisiteActor(PrevPop);
	AddTickPrerequisiteActor(&InPopulation);

	Population = &InPopulation;
	TargetKind = ETargetKind::PopulationInstance;
	CachedInstanceIndex = InstanceIndex;
	InstanceRefIdValue = (uint64)InPopulation.GetInstanceRefId(InstanceIndex).ID();
	TargetKey.Reset();
	ResolvePolicy.OnResolveSucceeded();

	UpdateTransformFromInstance();
	bResetInterp = true;
	bResetInterpPlayback = true;
}

void AITwinCameraTargetActor::SetFixedWorldTarget(FVector const& WorldPosition)
{
	if (AITwinPopulation* PrevPop = Population.Get())
		RemoveTickPrerequisiteActor(PrevPop);

	Population = nullptr;
	TargetKind = ETargetKind::FixedWorldPosition;
	CachedInstanceIndex = INDEX_NONE;
	InstanceRefIdValue = 0;
	TargetKey.Reset();
	ResolvePolicy.OnResolveSucceeded();

	SetActorTransform(FTransform(FRotator::ZeroRotator, WorldPosition));
	bResetInterp = true;
	bResetInterpPlayback = true;
}

bool AITwinCameraTargetActor::IsTargetValid() const
{
	if (TargetKind == ETargetKind::FixedWorldPosition)
		return true;
	return TargetKind == ETargetKind::PopulationInstance
		&& Population.IsValid()
		&& CachedInstanceIndex != INDEX_NONE;
}

namespace
{
	//! The frame the offset is expressed in. In LocationOnly the instance's rotation is
	//! discarded, so that a turning car translates the camera without swinging it around.
	FTransform FollowBase(FTransform const& InstanceTM,
						  AITwinCameraTargetActor::EFollowSpace Space)
	{
		if (Space == AITwinCameraTargetActor::EFollowSpace::LocationOnly)
			return FTransform(FRotator::ZeroRotator, InstanceTM.GetLocation());
		return FTransform(InstanceTM.GetRotation(), InstanceTM.GetLocation()); // drop scale
	}
}

void AITwinCameraTargetActor::SetFollowOffset(FTransform const& Offset, EFollowSpace Space)
{
	FollowOffset = Offset;
	FollowSpace = Space;
	bHasFollowOffset = true;
}

void AITwinCameraTargetActor::ClearFollowOffset()
{
	bHasFollowOffset = false;
}

FTransform AITwinCameraTargetActor::MakeFollowOffsetFromWorld(FTransform const& World,
															  EFollowSpace Space) const
{
	if (!IsTargetValid() || !IsInstanceTarget())
		return FTransform::Identity;
	return World.GetRelativeTransform(FollowBase(GetActorTransform(), Space));
}

TOptional<FTransform> AITwinCameraTargetActor::GetFollowWorldTransform() const
{
	if (!bHasFollowOffset || !IsTargetValid() || !IsInstanceTarget())
		return {};
	FTransform const Offset = ITwinFollowOffsetCurve::Resolve(FollowOffsetKeys, FollowTime, FollowOffset);
	return Offset * FollowBase(GetActorTransform(), FollowSpace);
}

void AITwinCameraTargetActor::OnViewPlacedFromFollow()
{
	if (IsTargetValid() && IsInstanceTarget())
		FreeViewBase = FollowBase(GetActorTransform(), FollowSpace);
}

FTransform AITwinCameraTargetActor::WorldToTargetSpace(FTransform const& World) const
{
	if (!IsTargetValid())
		return World;
	return World.GetRelativeTransform(GetActorTransform());
}

FTransform AITwinCameraTargetActor::TargetSpaceToWorld(FTransform const& Relative) const
{
	if (!IsTargetValid())
		return Relative;
	return Relative * GetActorTransform();
}

void AITwinCameraTargetActor::SetDrivesPlayerView(bool bInDrivesPlayerView)
{
	if (bInDrivesPlayerView && !bDrivesPlayerView)
	{
		// Taking over the view: LastLookatTrackingRotation may be stale (it was last written
		// by another clip's proxy or by the cine camera), so snap instead of interpolating
		// from an unrelated orientation.
		bResetInterp = true;
		bResetInterpPlayback = true;
	}
	bDrivesPlayerView = bInDrivesPlayerView;
}

void AITwinCameraTargetActor::SetPlaybackActive(bool bActive)
{
	if (bPlaybackActive != bActive)
	{
		// Switching path: each one aims from a different location (the cine camera vs the pawn)
		// through the same shared LastLookatTrackingRotation, so both must snap rather than
		// interpolate from the other's result.
		bResetInterp = true;
		bResetInterpPlayback = true;

		if (bActive)
		{
			// New playback window: allow one static-instance re-check.
			ResolvePolicy.OnPlaybackStarted();
		}
	}
	bPlaybackActive = bActive;
}

void AITwinCameraTargetActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// Playback/export: modifier owns POV and refreshes proxy transforms explicitly.
	// Avoid double updates from two different frame phases.
	if (bPlaybackActive)
		return;

	// Instance targets are mirrored every frame; fixed targets are already represented by this
	// actor's transform.
	if (IsInstanceTarget())
		UpdateTransformFromInstance();

	if (!bDrivesPlayerView || !IsTargetValid() || !bEditArmed)
		return;

	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC)
		return;

	if (bFreeView && HasFollowOffset())
	{
		// Editor mode: the user moves the camera, which must still stay attached to the moving
		// instance. Carry the view along by re-expressing it against the new instance pose.
		FTransform const NewBase = FollowBase(GetActorTransform(), FollowSpace);
		if (FreeViewBase && !FreeViewBase->Equals(NewBase, UE_KINDA_SMALL_NUMBER))
		{
			// Use the controller's rotation, not the camera manager's (which lags by a frame):
			// writing the latter back would wipe the look input applied this frame. Do nothing
			// when the instance did not move, so the user's input is never touched.
			FVector const ViewPos = PC->GetPawnOrSpectator() ? PC->GetPawnOrSpectator()->GetActorLocation()
															   : FVector::ZeroVector;
			FTransform const Moved = ITwinFollowOffsetCurve::CarryView(
				FTransform(PC->GetControlRotation(), ViewPos), *FreeViewBase, NewBase);
			ScreenUtils::SetCurrentView(GetWorld(), Moved.GetLocation(), Moved.Rotator(),
				ScreenUtils::ESetViewMode::KeepCurrentViewTarget);
		}
		FreeViewBase = NewBase;
		return;
	}
	FreeViewBase.Reset();

	// Not playing back: make sure the next playback snaps to its target instead of
	// interpolating
	// (the two paths aim from different locations - the pawn vs the cine camera).
	bResetInterpPlayback = true;

	// Follow mode: the camera rides the instance, so place the view outright. The look-at (if
	// any) then re-aims it, which is what gives the "passenger looking at a building" case.
	TOptional<FTransform> const FollowTM = GetFollowWorldTransform();
	if (FollowTM)
	{
		ScreenUtils::SetCurrentView(GetWorld(), FollowTM->GetLocation(), FollowTM->Rotator());
	}

	ACineCameraActor* CineCam = CameraToDrive.Get();
	if (!CineCam || !CineCam->LookatTrackingSettings.bEnableLookAtTracking)
		return;

	FVector ViewPos(FVector::ZeroVector);
	FRotator ViewRot(FRotator::ZeroRotator);
	ScreenUtils::GetCurrentView(GetWorld(), ViewPos, ViewRot);

	FRotator const LookAt = ITwinLookAt::ComputeLookAtRotation(
		CineCam->LookatTrackingSettings, ViewPos, ViewRot, DeltaTime, bResetInterp);
	bResetInterp = false;

	ScreenUtils::SetCurrentViewRotation(GetWorld(), LookAt);
}

double AITwinCameraTargetActor::GetNowSeconds() const
{
	if (UWorld* World = GetWorld())
		return static_cast<double>(World->GetTimeSeconds());
	return 0.0;
}

void AITwinCameraTargetActor::UpdateTransformFromInstance()
{
	if (!IsInstanceTarget())
		return;

	AITwinPopulation* Pop = Population.Get();
	if (!Pop)
		return;

	// Instance indices shift when instances are removed (the SDK then calls
	// FITwinInstance::OnIndexChanged, but that is plain bookkeeping, not a notification we can
	// subscribe to). So we keep the index cached and only pay for the RefID -> index lookup
	// when the cached index no longer designates our instance.
	const AdvViz::SDK::RefID RefId = AdvViz::SDK::RefID::FromUInt64(InstanceRefIdValue);
	const bool bCacheStale =
		CachedInstanceIndex == INDEX_NONE
		|| CachedInstanceIndex >= Pop->GetNumberOfInstances()
		|| Pop->GetInstanceRefId(CachedInstanceIndex) != RefId;
	if (bCacheStale)
	{
		const bool bIsPathAnimated = Pop->IsPartOfPathAnimation();
		const double NowSec = GetNowSeconds();

		if (!ResolvePolicy.ShouldRetryNow(bIsPathAnimated, bPlaybackActive, NowSec))
			return;

		// O(N): only reached under policy above.
		CachedInstanceIndex = Pop->GetInstanceIndexFromRefId(RefId);
		if (CachedInstanceIndex == INDEX_NONE)
		{
			if (ResolvePolicy.ShouldLogMissingTargetOnce())
			{
				BE_LOGI("Timeline", "Tracked instance " << InstanceRefIdValue
					<< " no longer exists, keeping last known transform");
			}
			ResolvePolicy.OnResolveFailed(bIsPathAnimated, bPlaybackActive, NowSec);
			return;
		}

		ResolvePolicy.OnResolveSucceeded();
	}

	const bool bMoved = SetActorTransform(Pop->GetInstanceTransform(CachedInstanceIndex));
	ensureMsgf(bMoved, TEXT("Look-at proxy could not be moved (root component missing or static?)"));
}

void AITwinCameraTargetActor::RefreshFromInstance()
{
	UpdateTransformFromInstance();
}

bool AITwinCameraTargetActor::GetInstanceTarget(AITwinPopulation*& OutPopulation, int32& OutInstanceIndex) const
{
	if (!IsInstanceTarget())
		return false;
	if (!IsTargetValid())
		return false;
	OutPopulation = Population.Get();
	OutInstanceIndex = CachedInstanceIndex;
	return true;
}
