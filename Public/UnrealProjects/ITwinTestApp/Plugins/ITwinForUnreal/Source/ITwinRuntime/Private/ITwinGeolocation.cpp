/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinGeolocation.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include <ITwinGeolocation.h>
#include <CesiumGeoreference.h>
#include <EngineUtils.h>
#include <Engine/World.h>
#include <Kismet/GameplayStatics.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <Core/Tools/Log.h>
#include <Compil/AfterNonUnrealIncludes.h>
#include <Decoration/ITwinDecorationHelper.h>


/*static*/
TSharedPtr<FITwinGeolocation> FITwinGeolocation::Instance;

/*static*/
std::function<FITwinCartographicLocation(bool& bRequestInProgress)> FITwinGeolocation::GetDefaultGeoRefFct;

void FITwinGeolocation::CheckInit(UWorld& World)
{
	static const TCHAR* GeoRefName = TEXT("iTwinGeolocatedReference");
	// Preempt creation of the default georeference, to prevent Cesium from spawning a new one every when
	// spawning a Tileset (ie before we assign our own...)
	static const TCHAR* LocalRefName = TEXT("iTwinNonGeolocatedReference");
	if (!GeoReference.IsValid() || !LocalReference.IsValid())
	{
		for (TActorIterator<ACesiumGeoreference> GeorefIter(&World); GeorefIter; ++GeorefIter)
		{
			if (!GeoReference.IsValid() && (*GeorefIter)->GetName() == GeoRefName)
				GeoReference = *GeorefIter;
			if (!LocalReference.IsValid() && (*GeorefIter)->GetName() == LocalRefName)
				LocalReference = *GeorefIter;
		}
	}
	if (!GeoReference.IsValid())
	{
		FActorSpawnParameters Params;
		Params.Name = GeoRefName;
		GeoReference = World.SpawnActor<ACesiumGeoreference>(Params);
		GeoReference->SetOriginPlacement(EOriginPlacement::TrueOrigin); // here means "not yet inited"
		bNeedElevationEvaluation = false;
	#if WITH_EDITOR
		GeoReference->SetActorLabel(GeoRefName);
	#endif
		if (GeoReference->GetEllipsoid()->GetRadii().GetAbsMax() < 2.0)
		{
			BE_LOGE("ITwinAdvViz", "Corrupted ellipsoid (WGS84 asset missing?)");
		}

		if (GetDefaultGeoRefFct)
		{
			bool bDefaultGeoRefInProgress = false;
			FITwinCartographicLocation DefaultLocation = GetDefaultGeoRefFct(bDefaultGeoRefInProgress);
			ensureMsgf(!bDefaultGeoRefInProgress, TEXT("iTwin geo-ref request still in progress"));
			if (DefaultLocation.Longitude != 0. || DefaultLocation.Latitude != 0.)
			{
				SetCartographicLocation(World, DefaultLocation);
				bCanBypassCurrentLocation = true;
			}
		}
	}
	if (!LocalReference.IsValid())
	{
		FActorSpawnParameters Params;
		Params.Name = LocalRefName;
		LocalReference = World.SpawnActor<ACesiumGeoreference>(Params);
		LocalReference->Tags.Add(FName("DEFAULT_GEOREFERENCE")); // copied from CesiumGeoreference.cpp
		// For non-geolocated iModels, the mesh export service creates a hard-coded fake geolocation
		// by locating the center of the "project extents" at latitude & longitude 0.
		// So for those iModels we use a georeference located here.
		LocalReference->SetOriginPlacement(EOriginPlacement::CartographicOrigin);
		LocalReference->SetOriginLongitudeLatitudeHeight(FVector::ZeroVector);
	#if WITH_EDITOR
		LocalReference->SetActorLabel(LocalRefName);
	#endif
	}
}

/*static*/ TSharedPtr<FITwinGeolocation> FITwinGeolocation::Get(UWorld& World)
{
	if (!Instance)
	{
		// can happen if the IModel was created manually, outside of any instance of AITwinDigitalTwin
		Instance = MakeShared<FITwinGeolocation>();
	}
	Instance->CheckInit(World);
	return Instance;
}

#if WITH_TESTS
/*static*/ void FITwinGeolocation::UnlockLocation(UWorld& /*World*/)
{
	if (Instance)
	{
		Instance->bCanBypassCurrentLocation = true;
	}
}
#endif


/*static*/ bool FITwinGeolocation::IsDefaultGeoRefRequestInProgress()
{
	if (GetDefaultGeoRefFct)
	{
		bool bDefaultGeoRefInProgress = false;
		auto DefaultLoc = GetDefaultGeoRefFct(bDefaultGeoRefInProgress);
		return bDefaultGeoRefInProgress;
	}
	else
	{
		return false;
	}
}

/*static*/ bool FITwinGeolocation::FITwinGeolocation::IsInitialized()
{
	return Instance.IsValid();
}

void FITwinGeolocation::SetCartographicLocation(const UWorld& World, const FITwinCartographicLocation& Location)
{
	if (!ensure(GeoReference.IsValid()))
	{
		return;
	}

	GeoReference->SetOriginPlacement(EOriginPlacement::CartographicOrigin);
	GeoReference->SetOriginLongitudeLatitudeHeight(FVector(
		Location.Longitude,
		Location.Latitude,
		Location.Height.value_or(0.0)));
	bNeedElevationEvaluation = !Location.Height.has_value();

	// Update decoration geo-reference transform accordingly.
	AITwinDecorationHelper* DecoHelper = Cast<AITwinDecorationHelper>(
		UGameplayStatics::GetActorOfClass(&World, AITwinDecorationHelper::StaticClass()));
	if (DecoHelper)
	{
		DecoHelper->SetDecoGeoreference(Location);
	}
}
