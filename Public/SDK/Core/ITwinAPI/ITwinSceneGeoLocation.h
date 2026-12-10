/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinSceneGeoLocation.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#pragma once

#include "ITwinTypes.h"
#include "ITwinScene.h"

namespace AdvViz::SDK
{
	//! Converts a CartographicOrigin to an array { latitude, longitude, height }.
	//! The Scene API expects the array in that order.
	inline std::array<double, 3> ToSceneAPIGeoLocation(CartographicOrigin const& geoLocation)
	{
		// Scene API expects array in order { latitude, longitude, height }
		return {
			geoLocation.latitude,
			geoLocation.longitude,
			geoLocation.height
		};
	}

	//! Converts an array of { latitude, longitude, height } retrieved from the Scene API
	//! to a CartographicOrigin.
	inline CartographicOrigin FromSceneAPIGeoLocation(std::array<double, 3> const& geoLocation)
	{
		// Scene API uses an array in order { latitude, longitude, height }
		return {
			geoLocation[0],
			geoLocation[1],
			geoLocation[2]
		};
	}
}
