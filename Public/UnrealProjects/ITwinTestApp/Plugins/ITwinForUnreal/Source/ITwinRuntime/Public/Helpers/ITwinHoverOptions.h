/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinHoverOptions.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include "CoreMinimal.h"
#include "ITwinHoverOptions.generated.h"


USTRUCT(BlueprintType, Category = "iTwin")
struct ITWINRUNTIME_API FITwinHoverOptions
{
	GENERATED_BODY()
public:
	//! Whether the iTwin Elements (in iModels) will be hovered.
	UPROPERTY()
	bool bHoverElement = false;

	//! Whether the iTwin materials (in iModels) will be hovered.
	UPROPERTY()
	bool bHoverMaterial = false;

	//! Whether the population instances will be hovered.
	UPROPERTY()
	bool bHoverPopulation = false;

	//! If population instances are hovered, indicates whether the hovering should be restricted
	//! to animated population instances.
	UPROPERTY()
	bool bRestrictToAnimatedPopulation = false;

	//! Returns true if any of the hover options are enabled.
	bool AnyHoverEnabled() const { return bHoverElement || bHoverMaterial || bHoverPopulation; }
};
