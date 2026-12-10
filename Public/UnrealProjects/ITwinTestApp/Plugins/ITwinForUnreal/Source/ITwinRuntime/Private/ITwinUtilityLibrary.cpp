/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinUtilityLibrary.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include <ITwinUtilityLibrary.h>
#include <ITwinRuntime/Private/Compil/SanitizedPlatformHeaders.h>
#include <Cesium3DTiles/BoundingVolume.h>
#include <CesiumGeospatial/LocalHorizontalCoordinateSystem.h>
#include <IncludeCesium3DTileset.h>
#include <CesiumGeoreference.h>
#include <ITwinGeolocation.h>
#include <ITwinIModel.h>
#include <ITwinWebServices/ITwinWebServices_Info.h>

#include <Engine/GameViewportClient.h>
#include <Engine/World.h>
#include <GameFramework/Pawn.h>
#include <GameFramework/PlayerController.h>
#include <GameFramework/PlayerStart.h>
#include <Kismet/GameplayStatics.h>
#include <Kismet/KismetMathLibrary.h>
#include <UObject/UObjectIterator.h>

#if WITH_EDITOR
	#include "Editor.h"
	#include "EditorViewportClient.h"
	#include "LevelEditorViewport.h"
#endif // WITH_EDITOR

FTransform UITwinUtilityLibrary::Inverse(FTransform const& Transform)
{
	return FTransform(Transform.ToMatrixWithScale().Inverse());
}

FRotator UITwinUtilityLibrary::ConvertRotator_ITwinToUnreal(const FRotator& ITwinRotator)
{
	// Roll must be negated.
	// This has been deduced from comparing the implementations of the functions that transform angles to matrix:
	// - iTwin: YawPitchRollAngles.toMatrix3d()
	// - Unreal: TRotationTranslationMatrix ctor
	// With this adjustment, both functions return same matrix.
	return {ITwinRotator.Pitch, ITwinRotator.Yaw, -ITwinRotator.Roll};
}

FMatrix UITwinUtilityLibrary::ConvertMatrix_GlmToUnreal(const glm::dmat4& m)
{
	return FMatrix(
		FVector(m[0].x, m[0].y, m[0].z),
		FVector(m[1].x, m[1].y, m[1].z),
		FVector(m[2].x, m[2].y, m[2].z),
		FVector(m[3].x, m[3].y, m[3].z));
}

/// [iModel spatial coords]->[ECEF space]
/// - If the iModel is geolocated, then the transform is given by the iModel.
/// - If the iModel is not geolocated, the mesh export service creates a hard-coded fake geolocation
///   by locating the center of the "project extents" at latitude & longitude 0.
///
/// Note: According to https://www.itwinjs.org/reference/core-common/imodels/eceflocationprops/,
/// we should use the Transform member if valid, then the xVector & yVector fields if valid,
/// otherwise use Origin & Orientation.
/// Here we use Origin & Orientation since they seem to be always valid.
/// TODO: follow order of precedence above.
///
/// TODO: we are not yet handling neither globalOrigin nor geographicCoordinateSystem.
/// In https://www.itwinjs.org/learning/geolocation/, we do the "2. Linear" case but not the "3. Projected" case.
/// It says the Ecef Location is "the position of the iModel's Global Origin in ECEF coordinates", and just
/// above it says "The Global Origin is added to spatial coordinates before converting them to Cartographic
/// coordinates" (I find it confusing that they use "global origin" for both the true *point* of origin of the
/// iModel, and for the offset to apply to internal iModel spatial coordinates to get their true coords based on
/// the global origin point...).
/// Alas I have yet to find an iModel with a non-zero global origin...
FTransform UITwinUtilityLibrary::GetIModelToEcefTransform(const AITwinIModel* IModel)
{
	namespace CesiumGS = CesiumGeospatial;
	if (IModel->GetEcefLocation())
	{
		return FTransform(
			UITwinUtilityLibrary::ConvertRotator_ITwinToUnreal(IModel->GetEcefLocation()->Orientation),
			IModel->GetEcefLocation()->Origin);
	}
	else
	{
		return (IModel->GetProjectExtents()
				? FTransform(-0.5 * (IModel->GetProjectExtents()->Low + IModel->GetProjectExtents()->High))
				: FTransform::Identity)
			* UKismetMathLibrary::Conv_MatrixToTransform(UITwinUtilityLibrary::ConvertMatrix_GlmToUnreal(
				CesiumGS::LocalHorizontalCoordinateSystem(
					CesiumGS::Ellipsoid::WGS84.cartographicToCartesian(CesiumGS::Cartographic(0, 0)))
				.getLocalToEcefTransformation()));
	}
}

/// See GetIModelToEcefTransform
FTransform UITwinUtilityLibrary::GetEcefToIModelTransform(const AITwinIModel* IModel)
{
	namespace CesiumGS = CesiumGeospatial;
	if (IModel->GetEcefLocation())
	{
		return UITwinUtilityLibrary::Inverse(FTransform(
			UITwinUtilityLibrary::ConvertRotator_ITwinToUnreal(IModel->GetEcefLocation()->Orientation),
			IModel->GetEcefLocation()->Origin));
	}
	else
	{
		return UKismetMathLibrary::Conv_MatrixToTransform(ConvertMatrix_GlmToUnreal(
				CesiumGS::LocalHorizontalCoordinateSystem(
					CesiumGS::Ellipsoid::WGS84.cartographicToCartesian(CesiumGS::Cartographic(0, 0)))
				.getEcefToLocalTransformation()))
			* (IModel->GetProjectExtents()
				? FTransform(FRotator::ZeroRotator,
							 0.5 * (IModel->GetProjectExtents()->Low + IModel->GetProjectExtents()->High))
				: FTransform::Identity);
	}
}

namespace
{
	FTransform IModelTilesetToUnreal(const AITwinIModel* IModel)
	{
		if (!IModel) 
			return FTransform::Identity;
		if (!IModel->GetTileset())
			return IModel->ActorToWorld();
		// Because they are parented, this includes the iModel's transformation, which is usually where
		// iModel's placement customization is done (since tilesets are recreated on various occasions).
		// But in the unlikely case that someone has set a transformation on the tileset as well (in the
		// Editor, typically), let's take it into account but note that this means various data will be
		// wrong until we do RefreshTileset and ResetSchedules... For the SDK, we should probably listen
		// on any tileset transformation change in the UI and put it on the iModel instead (or discard)
		return IModel->GetTileset()->GetTransform();
	}

	inline TSoftObjectPtr<ACesiumGeoreference> GetGeoreferenceForIModel(const AITwinIModel* IModel)
	{
		const ACesium3DTileset* Tileset = IModel ? IModel->GetTileset() : nullptr;
		if (Tileset)
		{
			return Tileset->GetGeoreference();
		}
		TObjectIterator<APlayerController> Itr;
		if (!ensure(Itr))
		{
			return nullptr;
		}
		return Cast<ACesiumGeoreference>(UGameplayStatics::GetActorOfClass(
				Itr->GetWorld(), ACesiumGeoreference::StaticClass()));
	}

	inline APlayerController const* GetPlayerController()
	{
		TObjectIterator<APlayerController> Itr;
		if (!Itr)
		{
			// No player controller: during tests with no RHI, this is expected.
			ensure(GUsingNullRHI);
			return nullptr;
		}
		APlayerController const* Controller = *Itr;
		ensure(Controller || GUsingNullRHI);
		return Controller;
	}

	inline APawn const* GetPlayerControllerPawn()
	{
		APlayerController const* Controller = GetPlayerController();
		APawn const* Pawn = (Controller ? Controller->GetPawn() : nullptr);
		return Pawn;
	}
}

FTransform UITwinUtilityLibrary::GetEcefToUnrealTransform(const AITwinIModel* IModel,
	FTransform& EcefToUntransformedIModelInUE)
{
	// [ECEF space]->[Unreal space].
	const auto Georeference = GetGeoreferenceForIModel(IModel);
	EcefToUntransformedIModelInUE = Georeference
		? UKismetMathLibrary::Conv_MatrixToTransform(
			Georeference->ComputeEarthCenteredEarthFixedToUnrealTransformation())
		: FTransform::Identity;
	return EcefToUntransformedIModelInUE * IModelTilesetToUnreal(IModel);
}

FTransform UITwinUtilityLibrary::GetUnrealToEcefTransform(const AITwinIModel* IModel)
{
	const auto Georeference = GetGeoreferenceForIModel(IModel);
	const FTransform UnrealToECEF = Georeference
		? UKismetMathLibrary::Conv_MatrixToTransform(
			Georeference->ComputeUnrealToEarthCenteredEarthFixedTransformation())
		: FTransform::Identity;
	return UITwinUtilityLibrary::Inverse(IModelTilesetToUnreal(IModel))
		* UnrealToECEF;
}

FTransform UITwinUtilityLibrary::StandardizeAndFixAngles(FTransform Transform)
{
	// "Standardize" transform, otherwise camera (in case of saved view) orientation will be wrong for some
	// reason (clamping of rotations?).
	Transform = UKismetMathLibrary::Conv_MatrixToTransform(
		UKismetMathLibrary::Conv_TransformToMatrix(Transform));
	// Another fix for when saved view looks perfectly up or down (ie. pitch is +-90).
	// In this case, and although 3D apps (eg Design Review) generally do not allow to have a non-zero roll
	// angle, it may happen that we end up with a non-zero roll here.
	// Indeed, when pitch is +-90, yaw and roll have same effect (this is the "gimbal lock" phenomenon).
	// Problem is, Unreal does not correctly handle case when camera roll is non-zero, for example
	// camera roll may just be ignored, leading to incorrect orientation.
	// So, what we do is just add the roll to the yaw and reset the roll.
	// Also, even after this fix is done, having the pitch at +-90 may still cause issues, as if Unreal
	// introduces a non-zero roll which completely breaks manual orientation using the mouse.
	// So as a workaround we slightly offset the pitch.
	auto Rotator = Transform.Rotator();
	constexpr auto MaxPitch = 90-1e-5;
	if (std::abs(Rotator.Pitch) > MaxPitch)
	{
		// Saved view is looking perfectly up or down.
		// Offset pitch as explained above.
		Rotator.Pitch = std::clamp(Rotator.Pitch, -MaxPitch, MaxPitch);
		// Transfer roll to yaw as explained above.
		Rotator.Yaw += Rotator.Roll;
		Rotator.Roll = 0;
		Transform.SetRotation(FQuat(Rotator));
	}
	// If this assert is triggered, this means the saved view has a non-null roll but is not looking
	// perfectly up or down. This case is not handled.
	// RQ: replaced check by ensure here to avoid crash
	// JDE: discard it completely as we are aware of the problem and do not plan to resolve it...
	//ensure(std::abs(Rotator.Roll) < 1e-5);
	return Transform;
}

FTransform UITwinUtilityLibrary::GetIModelToUnrealTransform(const AITwinIModel* IModel)
{
	FTransform Temp;
	return StandardizeAndFixAngles(GetIModelToEcefTransform(IModel) * GetEcefToUnrealTransform(IModel, Temp));
}

void UITwinUtilityLibrary::GetIModelCoordinateConversions(AITwinIModel const& IModel,
														  FITwinCoordConversions& OutCoordConv)
{
	FTransform const IModelToEcefTransform = GetIModelToEcefTransform(&IModel);
	OutCoordConv.IModelToUnreal = IModelToEcefTransform
		* GetEcefToUnrealTransform(&IModel,
			/*actually EcefToUntransformedIModelInUE:*/OutCoordConv.IModelToUntransformedIModelInUE);
	OutCoordConv.IModelToUntransformedIModelInUE = IModelToEcefTransform
		* OutCoordConv.IModelToUntransformedIModelInUE;
	OutCoordConv.UnrealToIModel = UITwinUtilityLibrary::Inverse(OutCoordConv.IModelToUnreal);

	OutCoordConv.IModelTilesetTransform = StandardizeAndFixAngles(IModelTilesetToUnreal(&IModel));
	OutCoordConv.IModelToUnreal = StandardizeAndFixAngles(OutCoordConv.IModelToUnreal);
	OutCoordConv.IModelToUntransformedIModelInUE =
		StandardizeAndFixAngles(OutCoordConv.IModelToUntransformedIModelInUE);
	OutCoordConv.UnrealToIModel = StandardizeAndFixAngles(OutCoordConv.UnrealToIModel);
}

FTransform UITwinUtilityLibrary::GetSavedViewUnrealTransform(const AITwinIModel* IModel,
															 const FSavedView& SavedView)
{
	// Note: "iModel spatial coordinates" is the dedicated term for the native iModel cartesian coordinate
	// system (see https://www.itwinjs.org/learning/glossary/#spatial-coordinate-system and
	// https://www.itwinjs.org/learning/geolocation/), in which are expressed the globalOrigin & projectExtents
	// properties of iModels (https://www.itwinjs.org/reference/core-common/imodels/imodel/)
	//
	// We have to build a transform that converts from Unreal camera space to Unreal world space.
	// This is done by combining these transforms:
	// [Unreal camera space]->[IModel camera space]->[iModel spatial coords]->[ECEF space]->[Unreal space].
	// 
	// We also handle the case where IModel is null, happens when the saved view is only attached to an itwin
	// and not to an imodel
	auto Transform =
		// [Unreal camera space with camera pointing towards X+ (Unreal convention)]
		// ->[Unreal camera space with camera pointing towards Z- (ITwin convention)]
		FTransform(FRotator(-90, 0, -90))
		// [Left-handed]->[Right-handed], thus getting IModel camera space.
		* FTransform(FRotator::ZeroRotator, FVector::ZeroVector, FVector(1, -1, 1))
		// [IModel camera space]->[iModel spatial coords]
		// Note: matrix built from camera angles transform from world space to camera space,
		// and we want to convert from camera space to world space, hence the inverse. 
		* FTransform(
			ConvertRotator_ITwinToUnreal(SavedView.Angles).GetInverse(),
			SavedView.Origin)
		* (IModel ? GetIModelToEcefTransform(IModel) : FTransform::Identity);
	FTransform Temp;
	return StandardizeAndFixAngles(Transform * GetEcefToUnrealTransform(IModel, Temp));
}

void UITwinUtilityLibrary::GetIModelBaseFromUnrealTransform(const AITwinIModel* IModel,
	const FTransform& Transform, FVector& Location_ITwin, FRotator& Rotation_ITwin)
{
	auto ITwinTransform =
		FTransform(FRotator::ZeroRotator, FVector::ZeroVector, FVector(1, -1, 1))
		* FTransform(FRotator(0, 90, 90))
		* Transform * GetUnrealToEcefTransform(IModel)
		* (IModel ? GetEcefToIModelTransform(IModel) : FTransform::Identity);
	Location_ITwin = ITwinTransform.GetLocation();
	Rotation_ITwin = ITwinTransform.Rotator().GetInverse();
	Rotation_ITwin.Roll *= -1.0;
	//This seems to invert the matrix->transfo->matrix trick?
	Rotation_ITwin.Yaw += 180.0;
}

namespace
{
	/// Deprojects a viewport pixel to a world ray, for a camera given by its transform (X forward, Y right, Z up).
	/// Used when no player controller is available (Editor viewports).
	void DeprojectFromCameraTransform(const FTransform& CameraTransform, float HorizontalFOVDeg,
		FVector2D const& ViewportSize, FVector2D const& ScreenPosition, FVector& OutWorldLoc, FVector& OutWorldDir)
	{
		const double TanHalfHorizontalFOV = FMath::Tan(FMath::DegreesToRadians(HorizontalFOVDeg) * 0.5);
		const double AspectRatio = ViewportSize.X / ViewportSize.Y;
		const double TanHalfVerticalFOV = TanHalfHorizontalFOV / AspectRatio;
		// Normalized device coordinates, in [-1, 1], with Y pointing up.
		const double NdcX = 2.0 * ScreenPosition.X / ViewportSize.X - 1.0;
		const double NdcY = 1.0 - 2.0 * ScreenPosition.Y / ViewportSize.Y;
		OutWorldLoc = CameraTransform.GetTranslation();
		OutWorldDir = (CameraTransform.GetUnitAxis(EAxis::X)
			+ NdcX * TanHalfHorizontalFOV * CameraTransform.GetUnitAxis(EAxis::Y)
			+ NdcY * TanHalfVerticalFOV * CameraTransform.GetUnitAxis(EAxis::Z)).GetSafeNormal();
	}
}

void UITwinUtilityLibrary::GetSavedViewFrustumFromUnrealTransform(const AITwinIModel* IModel, 
	const FTransform& Transform, FSavedView& SavedView)
{
	//0. Get current camera position/direction, from the player controller if any, or the editor viewport
	APlayerController const* PlayerController = GetPlayerController();
	FVector CamPosition = Transform.GetTranslation();
	FVector CamDir = Transform.GetUnitAxis(EAxis::X);
	UWorld* World = IModel ? IModel->GetWorld() : nullptr;
	FVector2D ViewportSize, ScreenPosition;
	float HorizontalFOVDeg = 90.f;
	// Deprojects a screen position to a world ray, using the player controller or the editor viewport
	TFunction<bool(FVector2D const&, FVector&, FVector&)> DeprojectScreen;
	if (PlayerController)
	{
		ULocalPlayer* LocalPlayer = PlayerController->GetLocalPlayer();
		if (!LocalPlayer || !LocalPlayer->ViewportClient)
			return;
		if (!World)
			World = PlayerController->GetWorld();
		LocalPlayer->ViewportClient->GetViewportSize(ViewportSize);
		if (PlayerController->PlayerCameraManager)
			HorizontalFOVDeg = PlayerController->PlayerCameraManager->GetFOVAngle();
		DeprojectScreen = [PlayerController](FVector2D const& Pos, FVector& OutLoc, FVector& OutDir)
			{
				return PlayerController->DeprojectScreenPositionToWorld(Pos.X, Pos.Y, OutLoc, OutDir);
			};
	}
	else
	{
#if WITH_EDITOR
		if (!GEditor)
			return;
		FViewport* ActiveViewport = GEditor->GetActiveViewport();
		FEditorViewportClient* ViewportClient = ActiveViewport
			? static_cast<FEditorViewportClient*>(ActiveViewport->GetClient()) : nullptr;
		if (!ActiveViewport || !ViewportClient)
			return;
		if (!World)
			World = GEditor->GetEditorWorldContext().World();
		FIntPoint const SizeXY = ActiveViewport->GetSizeXY();
		ViewportSize = FVector2D(SizeXY.X, SizeXY.Y);
		if (ViewportSize.X <= 0.0 || ViewportSize.Y <= 0.0)
			return;
		HorizontalFOVDeg = ViewportClient->ViewFOV;
		DeprojectScreen =
			[Transform, ViewportSize, HorizontalFOVDeg](FVector2D const& Pos, FVector& OutLoc, FVector& OutDir)
			{
				DeprojectFromCameraTransform(Transform, HorizontalFOVDeg, ViewportSize, Pos, OutLoc, OutDir);
				return true;
			};
#else
		return;
#endif // WITH_EDITOR
	}
	if (!World)
		return;
	float AspectRatio = (float)ViewportSize.X / ViewportSize.Y;
	//1. Find center (x,y) of the viewport screen in pixels
	ScreenPosition = 0.5 * ViewportSize;
	//2. Get world coords of center screen position
	FVector WorldLoc, WorldDir;
	if (!DeprojectScreen(ScreenPosition, WorldLoc, WorldDir))
		return;
	//3. Get coords of intersection between CamDir and IModel
	TArray<FHitResult> AllHits;
	FComponentQueryParams queryParams;
	queryParams.bReturnFaceIndex = true;
	FVector::FReal const TraceExtent = 1000 * 100 /*ie 1km*/;
	FVector const TraceStart = WorldLoc;
	FVector const TraceEnd = WorldLoc + WorldDir * TraceExtent;
	bool bFrontIntersectionFound = World->LineTraceMultiByObjectType(AllHits, TraceStart, TraceEnd,
		FCollisionObjectQueryParams::AllObjects, queryParams);
	TArray<FHitResult> BackHits;
	bool bHasBackHits = World->LineTraceMultiByObjectType(BackHits, TraceEnd, TraceStart,
		FCollisionObjectQueryParams::AllObjects, queryParams);
	if (bHasBackHits && !bFrontIntersectionFound)
		AllHits = BackHits;
	//4. Compute coords of the "origin" of the view frustum (left bottom point of the far plane)
	bool bIntersectionFound = bFrontIntersectionFound || bHasBackHits;
	FVector TargetPoint = bIntersectionFound? AllHits[0].ImpactPoint:WorldLoc;
	FVector Normal = -CamDir;
	ScreenPosition = ViewportSize * FVector2D(0, 1);
	DeprojectScreen(ScreenPosition, WorldLoc, WorldDir);
	FVector Inter = bIntersectionFound?
		FMath::LinePlaneIntersection(WorldLoc, WorldLoc + WorldDir * 10000.0, TargetPoint, Normal):WorldLoc;	
	float FocusDist_UE = FVector::Dist(TargetPoint, CamPosition);
	float FocusDist_ITwin = FocusDist_UE / 100.;
	SavedView.FocusDist = FocusDist_ITwin;
	// Frustum size at the focus distance depends on the horizontal FOV (default 90 deg if unavailable)
	const double HalfWidth = FocusDist_ITwin * FMath::Tan(FMath::DegreesToRadians(HorizontalFOVDeg) * 0.5);
	SavedView.Extents = { 2.0 * HalfWidth, (2.0 * HalfWidth) / AspectRatio, FocusDist_ITwin };
	FRotator DummyRotator = FRotator::ZeroRotator;
	FVector FarBottomLeft;
	UITwinUtilityLibrary::GetIModelBaseFromUnrealTransform(IModel, FTransform(Inter), FarBottomLeft, DummyRotator);
	SavedView.FrustumOrigin = FarBottomLeft;
}

/*static*/ const AActor* UITwinUtilityLibrary::GetPawnActor()
{
	return GetPlayerControllerPawn();
}

/*static*/ std::optional<double> UITwinUtilityLibrary::GetCameraFOV()
{
	APlayerController const* Controller = GetPlayerController();
	if (!Controller || !Controller->PlayerCameraManager)
		return std::nullopt;
	return std::make_optional<double>(Controller->PlayerCameraManager->GetFOVAngle());
}

/*static*/ std::optional<double> UITwinUtilityLibrary::GetViewportAspectRatio()
{
	APlayerController const* Controller = GetPlayerController();
	if (!Controller)
		return std::nullopt;

	// A constrained aspect ratio wins: it is what is actually rendered, whatever
	// the viewport shape (letterboxing).
	if (Controller->PlayerCameraManager)
	{
		FMinimalViewInfo const POV = Controller->PlayerCameraManager->GetCameraCacheView();
		if (POV.bConstrainAspectRatio && POV.AspectRatio > KINDA_SMALL_NUMBER)
			return std::make_optional<double>(POV.AspectRatio);
	}
	ULocalPlayer const* LocalPlayer = Controller->GetLocalPlayer();
	if (LocalPlayer && LocalPlayer->ViewportClient)
	{
		FVector2D ViewportSize(0., 0.);
		LocalPlayer->ViewportClient->GetViewportSize(ViewportSize);
		if (ViewportSize.Y > KINDA_SMALL_NUMBER)
			return std::make_optional<double>(ViewportSize.X / ViewportSize.Y);
	}
	return std::nullopt;
}

void UITwinUtilityLibrary::GetSavedViewFrustumFromPlayerController(const AITwinIModel* IModel,
																   FSavedView& SavedView)
{
	APlayerController const* PlayerController = IModel->GetWorld()->GetFirstPlayerController();
	if (!PlayerController)
		return;
	APawn const* Pawn = PlayerController->GetPawnOrSpectator();
	if (!Pawn)
		return;
	GetSavedViewFrustumFromUnrealTransform(IModel, Pawn->GetActorTransform(), SavedView);
}

FSavedView UITwinUtilityLibrary::GetSavedViewFromUnrealTransform(const AITwinIModel* IModel,
																 const FTransform& Transform)
{
	FSavedView SavedView;
	GetSavedViewFrustumFromUnrealTransform(IModel, Transform, SavedView);
	GetIModelBaseFromUnrealTransform(IModel, Transform, SavedView.Origin, SavedView.Angles);
	return SavedView;
}

bool UITwinUtilityLibrary::GetSavedViewFromPlayerController(const AITwinIModel* IModel,
															FSavedView& OutSavedView)
{
	APawn const* Pawn = GetPlayerControllerPawn();
	if (!Pawn)
		return false;
	const auto Location_UE = Pawn->GetActorLocation();
	const auto Rotation_UE = Pawn->GetActorRotation();
	auto Transform = FTransform(Rotation_UE, Location_UE);
	OutSavedView = GetSavedViewFromUnrealTransform(IModel, Transform);
	return true;
}

bool UITwinUtilityLibrary::GetSavedViewFromCurrentViewpoint(const AITwinIModel* IModel, FSavedView& OutSavedView)
{
	if (!GetSavedViewFromPlayerController(IModel, OutSavedView))
	{
		if (GUsingNullRHI)
		{
			// for unit tests, use a default viewpoint
			OutSavedView = GetSavedViewFromUnrealTransform(IModel,
				FTransform(FRotator::ZeroRotator, FVector::ZeroVector));
			return true;
		}

#if WITH_EDITOR
		// Not in-game nor PIE, try to get the current Editor viewport instead.
		auto* PoV = StaticCast<FEditorViewportClient*>(GEditor->GetActiveViewport()->GetClient());
		if (PoV)
		{
			OutSavedView = GetSavedViewFromUnrealTransform(IModel,
				FTransform(PoV->GetViewTransform().GetRotation(), PoV->GetViewTransform().GetLocation()));
			return true;
		}
#endif // WITH_EDITOR
		return false;
	}
	return true;
}

/*static*/ void UITwinUtilityLibrary::ZoomOn(FBox const& FocusBBox, UWorld* World,
											 double MinDistanceToCenter /*= 10000*/)
{
	if (!ensure(World)) return;
	auto* PlayerController = World->GetFirstPlayerController();
	APawn* Pawn = PlayerController ? PlayerController->GetPawnOrSpectator() : nullptr;

	static FVector HomeForwardDir;
	static FRotator HomeOrientation;
	static bool initstatic = false;
	if (!initstatic)
	{
		TArray<AActor*> PlayerStarts;
		UGameplayStatics::GetAllActorsOfClass(World, APlayerStart::StaticClass(), PlayerStarts);
		if (!PlayerStarts.IsEmpty())
		{
			HomeForwardDir = PlayerStarts[0]->GetActorForwardVector();
			HomeOrientation = PlayerStarts[0]->GetActorRotation();
		}
		initstatic = true;
	}

	if (Pawn)
	{
		FVector const NewPawLocation = FocusBBox.GetCenter()
			// "0.2" is empirical, "projectExtents" is usually quite larger than the model itself
			- FMath::Max(0.2 * FocusBBox.GetSize().Length(), MinDistanceToCenter) * HomeForwardDir;
		Pawn->SetActorLocation(NewPawLocation, false, nullptr, ETeleportType::TeleportPhysics);
		PlayerController->SetControlRotation(HomeOrientation);
	}
	else // not in-game nor PIE
	{
#if WITH_EDITOR
		auto* PoV = StaticCast<FEditorViewportClient*>(GEditor->GetActiveViewport()->GetClient());
		if (PoV)
		{
			// I find it confusing to change the orientation when zooming :/ Since this is only for debugging,
			// I will skip it when in the Editor
			FVector const NewCamLocation = FocusBBox.GetCenter()
				// "0.2" is empirical, "projectExtents" is usually quite larger than the model itself
				- FMath::Max(0.2 * FocusBBox.GetSize().Length(), MinDistanceToCenter)
					* PoV->GetViewTransform().GetRotation().Vector();
			PoV->SetViewLocation(NewCamLocation);
		}
#endif // WITH_EDITOR
	}
}

/*static*/
std::optional<CesiumGeometry::OrientedBoundingBox> UITwinUtilityLibrary::GetOrientedBoundingBox(ACesium3DTileset* TilesetActor)
{
	const Cesium3DTilesSelection::Tileset* pTileset = ensure(TilesetActor) ? TilesetActor->GetTileset() : nullptr;
	const Cesium3DTilesSelection::Tile* pRootTile = pTileset ? pTileset->getRootTile() : nullptr;
	const ACesiumGeoreference* pGeoreference = ensure(TilesetActor) ? TilesetActor->ResolveGeoreference() : nullptr;

	if (pRootTile && pGeoreference)
	{
		return Cesium3DTiles::getOrientedBoundingBoxFromBoundingVolume(
			pRootTile->getBoundingVolume(),
			pGeoreference->GetEllipsoid()->GetNativeEllipsoid());
	}
	else
	{
		return std::nullopt;
	}
}

/*static*/FBox UITwinUtilityLibrary::GetUnrealAxisAlignBoundingBox(ACesium3DTileset* Tileset)
{
	auto const OBB_opt = GetOrientedBoundingBox(Tileset);
	if (!OBB_opt)
	{
		// Return an invalid box.
		return FBox();
	}
	CesiumGeometry::OrientedBoundingBox const& obb = OBB_opt.value();

	std::array<glm::dvec3, 8> corners = { glm::dvec3(1.,1.,1.),  glm::dvec3(-1.,1.,1.),  glm::dvec3(-1.,-1.,1.),  glm::dvec3(1.,-1.,1.),
										 glm::dvec3(1.,1.,-1.), glm::dvec3(-1.,1.,-1.), glm::dvec3(-1.,-1.,-1.), glm::dvec3(1.,-1.,-1.)
	};

	const ACesiumGeoreference* pGeoreference = Tileset->ResolveGeoreference();
	FBox box;
	for (const glm::dvec3& corner : corners)
	{
		glm::dvec3 cornerPos = obb.getCenter() + obb.getHalfAxes() * corner;
		FVector cornerPos2(cornerPos.x, cornerPos.y, cornerPos.z);
		box += pGeoreference->TransformEarthCenteredEarthFixedPositionToUnreal(
			cornerPos2);
	}
	return box;
}
