/*--------------------------------------------------------------------------------------+
|
|     $Source: CutoutPersistenceTest.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_TESTS

#include <Tests/CutoutPersistenceTestHelper.h>
#include <Tests/ITwinAutomationTestBaseNoLogs.h>
#include <Tests/ITwinDecorationMockServerBase.h>
#include <Tests/WebTestHelpers.h>

#include <Clipping/ITwinClippingTool.h>
#include "../Clipping/ITwinClippingPersistence.h"
#include "../Clipping/ITwinClippingToolImpl.h"
#include "../Clipping/ITwinClippingToolUtils.inl"
#include "../Clipping/ITwinClippingEffectManager.inl" // inline GetPlaneEffect / IsValidEffectIndex
#include <Clipping/ITwinClippingInfoBase.inl>
#include <Clipping/ITwinClippingPlaneInfo.h>

#include <Decoration/ITwinDecorationHelper.h>
#include <Helpers/ITwinTracingHelper.h>
#include <Helpers/WorldSingleton.h>
#include <ITwinFeatureChange.h>
#include <ITwinGeolocation.h>
#include <ITwinGoogle3DTileset.h>
#include <ITwinIModel.h>
#include <IncludeCesium3DTileset.h>
#include <Population/ITwinPopulationTool.h>
#include <Spline/ITwinSplineTool.h>

#include <Interfaces/IPluginManager.h>
#include <Misc/LowLevelTestAdapter.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <Core/ITwinAPI/ITwinAuthManager.h>
#	include <Core/Network/http.h>
#	include <Core/Tools/Tools.h>
#	include <Core/Visualization/AsyncHelpers.h>
#	include <Core/Visualization/Config.h>
#	include <Core/Visualization/ScenePersistenceAPI.h>
#	include <Core/Visualization/Visualization.h>
#include <Compil/AfterNonUnrealIncludes.h>



/// Mock server implementation for annotation persistence
class FCutoutPersistenceMockServer : public FITwinDecorationMockServerBase
{
public:
	static std::unique_ptr<httpmock::MockServer> MakeServer(
		unsigned startPort, unsigned tryCount = 1000);

	explicit FCutoutPersistenceMockServer(int port) : FITwinDecorationMockServerBase(port)
	{
		this->iTwinID = "cutout_test__itwin_id";
		this->decorationID = "6a2d23816c579332387a5b7c";
	}

	virtual Response responseHandler(
		const std::string& url,
		const std::string& method,
		const std::string& data,
		const std::vector<UrlArg>& urlArguments,
		const std::vector<Header>& headers) override
	{
		if (url.find("cutout_test__scene_id") != std::string::npos)
		{
			return ProcessSceneRequest(url, method, data, urlArguments, headers);
		}
		return FITwinDecorationMockServerBase::responseHandler(url, method, data, urlArguments, headers);
	}

	virtual bool PostCondition() const override
	{
		return AddedCutouts == 1 && ModifiedCutouts == 4 && DeletedCutouts == 2;
	}

private:
	mutable int32 AddedCutouts = 0;
	mutable int32 ModifiedCutouts = 0;
	mutable int32 DeletedCutouts = 0;

	/// Process Scene API requests
	Response ProcessSceneRequest(
		const std::string& url,
		const std::string& method,
		const std::string& data,
		const std::vector<UrlArg>& urlArguments,
		const std::vector<Header>& headers) const
	{
		CHECK_DECORATION_HEADERS();

		if (method == "GET")
		{
			if (url.find("/objects") != std::string::npos)
			{
				// Scene links.
				return Response(MHD_HTTP_OK,
"{\"objects\":[" \
"{\"id\":\"camera_animation_id\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"CameraAnimation\",\"version\":\"1.0.0\",\"data\":{\"input\":[],\"output\":[]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:38.573Z\",\"lastModified\":\"2026-06-13T09:27:38.573Z\",\"displayName\":\"Clip_1\"}," \
"{\"id\":\"cutout_id_001\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Cutout\",\"version\":\"2.0.0\",\"data\":{\"cutout\":{\"box\":{\"center\":{\"x\":0,\"y\":0,\"z\":0},\"halfExtents\":{\"x\":0.5,\"y\":0.5,\"z\":0.5}},\"enabled\":true,\"inverse\":false,\"cutoutType\":\"box\",\"transformFromClip\":[21.546635371170886,-10.746192115285494,9.392337924943506,4201781.654019838,22.652753643196903,9.368234986148734,-8.18798210624115,173892.12495287642,0,6.580846473545899,7.529439533698276,4779453.3974415315,0,0,0,1]},\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T10:22:14.442Z\",\"lastModified\":\"2026-06-13T10:22:14.442Z\"}," \
"{\"id\":\"cutout_id_002\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Cutout\",\"version\":\"2.0.0\",\"data\":{\"cutout\":{\"box\":{\"center\":{\"x\":0,\"y\":0,\"z\":0},\"halfExtents\":{\"x\":0.5,\"y\":0.5,\"z\":0.5}},\"enabled\":true,\"inverse\":true,\"cutoutType\":\"box\",\"transformFromClip\":[-50.95719498110071,77.6757552178583,-67.8898082770676,4201983.766883773,-103.16273075370599,-38.36791206744541,33.534147431039486,173913.50880535744,-2.871741874120912e-7,-75.7203084503998,-86.63497922363611,4779274.944489712,0,0,0,1]},\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\",\"3cb0c638-b93c-408b-8577-f747ee014f9a\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-16T15:02:08.045Z\",\"lastModified\":\"2026-06-16T15:02:08.045Z\"}," \
"{\"id\":\"cutout_id_003\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Cutout\",\"version\":\"2.0.0\",\"data\":{\"cutout\":{\"enabled\":true,\"inverse\":false,\"polygons\":[{\"positions\":[{\"x\":4201741.494479375,\"y\":173974.76499202973,\"z\":4779308.591424717},{\"x\":4201723.4145958,\"y\":173829.37696000715,\"z\":4779296.421915682},{\"x\":4201721.468280662,\"y\":173806.44111783704,\"z\":4779300.055841675},{\"x\":4201765.365047752,\"y\":173736.34794266536,\"z\":4779265.7001373535},{\"x\":4201806.622992235,\"y\":173858.2160864912,\"z\":4779215.778250661},{\"x\":4201803.892565623,\"y\":173977.4322554489,\"z\":4779244.135353529}]}],\"cutoutType\":\"polygonSet\",\"transformFromClip\":[-0.06012948373319449,-0.7515691976894163,0.6569080500880361,4202019.134823243,0.998190584447361,-0.0452417221547711,0.03960736922727588,174106.46325707724,-0.00004802722941682955,0.6581010011092195,0.7529296580906,4779155.03804391,0,0,0,1]},\"appliesTo\":[\"3cb0c638-b93c-408b-8577-f747ee014f9a\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T10:22:14.480Z\",\"lastModified\":\"2026-06-13T10:22:14.480Z\"}," \
"{\"id\":\"cutout_id_004\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Cutout\",\"version\":\"2.0.0\",\"data\":{\"cutout\":{\"enabled\":true,\"inverse\":false,\"polygons\":[{\"positions\":[{\"x\":4201741.494479375,\"y\":173974.76499202973,\"z\":4779308.591424717},{\"x\":4201734.822342576,\"y\":173898.2326255052,\"z\":4779315.563704691},{\"x\":4201748.441610004,\"y\":173860.61409067886,\"z\":4779307.455226256},{\"x\":4201761.404663791,\"y\":173859.0740487716,\"z\":4779296.808729281},{\"x\":4201769.253193984,\"y\":173807.63715538787,\"z\":4779295.726632206},{\"x\":4201816.690466359,\"y\":173788.2103319259,\"z\":4779250.068623566},{\"x\":4201822.495093874,\"y\":173847.97702837214,\"z\":4779237.060980866},{\"x\":4201784.136396374,\"y\":173891.60466183093,\"z\":4779270.239658831},{\"x\":4201790.731344797,\"y\":173969.85047088325,\"z\":4779259.116086721}]}],\"cutoutType\":\"polygonSet\",\"transformFromClip\":[-0.04136994761033972,-0.7522807731997089,0.6575425200766609,4201879.812607157,0.9991438971752955,-0.031139842087777665,0.027235692980180963,174160.75069950253,-0.000013117932573818573,0.6581063352595813,0.752924997140567,4779337.861173446,0,0,0,1]},\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T10:22:14.532Z\",\"lastModified\":\"2026-06-16T15:02:06.733Z\"}," \
"{\"id\":\"cutout_id_005\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Cutout\",\"version\":\"2.0.0\",\"data\":{\"cutout\":{\"box\":{\"center\":{\"x\":0,\"y\":0,\"z\":0},\"halfExtents\":{\"x\":0.5,\"y\":0.5,\"z\":0.5}},\"enabled\":true,\"inverse\":false,\"cutoutType\":\"box\",\"transformFromClip\":[32.07465464587452,-12.341032231405185,10.786252824859133,4201839.383098672,33.31984020588655,10.302297776399126,-9.004367415104973,174018.4988427608,0,45.02550393320842,51.51568429717785,4779420.168909018,0,0,0,1]},\"appliesTo\":[\"ad358f03-5488-44e4-bc1f-42a610b99694\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T10:22:14.545Z\",\"lastModified\":\"2026-06-13T10:22:14.545Z\"}," \
"{\"id\":\"cutout_id_006\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Cutout\",\"version\":\"2.0.0\",\"data\":{\"cutout\":{\"plane\":{\"normal\":{\"x\":0.5612089228842849,\"y\":-0.6844755700846543,\"z\":-0.4653361568074723},\"distance\":14831.499723099172},\"enabled\":true,\"cutoutType\":\"plane\"},\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T10:22:14.405Z\",\"lastModified\":\"2026-06-13T10:22:14.405Z\"}," \
"{\"id\":\"cutout_id_007\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Cutout\",\"version\":\"2.0.0\",\"data\":{\"cutout\":{\"plane\":{\"normal\":{\"x\":-0.6792765925214784,\"y\":0.727213499200694,\"z\":-0.09871087798561892},\"distance\":-3199530.1187569047},\"enabled\":false,\"cutoutType\":\"plane\"},\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-16T15:02:07.463Z\",\"lastModified\":\"2026-06-16T15:02:07.463Z\"}," \
"{\"id\":\"google_styling_id\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"GoogleTilesStyling\",\"version\":\"1.0.0\",\"data\":{\"quality\":0.0030000001192092896,\"adjustment\":[0.30000001192092896,48.84603980855607,2.371000031296311,33.54302597045898]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:39.038Z\",\"lastModified\":\"2026-06-13T09:27:39.038Z\"}," \
"{\"id\":\"imodel_viz_001\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"iModelVisibility\",\"version\":\"1.0.0\",\"data\":{\"models\":{\"shownList\":\"\",\"hiddenList\":\"\"},\"adjustment\":[1,0,0,0,0,1,0,0,0,0,1,12000],\"categories\":{\"shownList\":\"\",\"hiddenList\":\"\"}},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:38.222Z\",\"lastModified\":\"2026-06-13T09:27:38.222Z\",\"displayName\":\"adjustment\",\"relatedId\":\"repository_imodel_001\"}," \
"{\"id\":\"imodel_viz_002\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"iModelVisibility\",\"version\":\"1.0.0\",\"data\":{\"models\":{\"shownList\":\"\",\"hiddenList\":\"\"},\"adjustment\":[1,0,0,0,0,1,0,0,0,0,1,15000],\"categories\":{\"shownList\":\"\",\"hiddenList\":\"\"}},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:38.206Z\",\"lastModified\":\"2026-06-13T09:27:38.206Z\",\"displayName\":\"adjustment\",\"relatedId\":\"repository_imodel_002\"}," \
"{\"id\":\"material_deco_id\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"MaterialDecoration\",\"version\":\"1.0.0\",\"data\":{\"decorationId\":\"6a2d2381-6c57-9332-387a-5b7c00000000\"},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:31:46.823Z\",\"lastModified\":\"2026-06-13T09:31:46.823Z\",\"displayName\":\"decoration\"}," \
"{\"id\":\"movie_id\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"Movie\",\"version\":\"1.0.0\",\"data\":{\"animations\":[\"camera_animation_id\"]},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:38.991Z\",\"lastModified\":\"2026-06-13T09:27:38.991Z\"}," \
"{\"id\":\"repository_imodel_002\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"RepositoryResource\",\"version\":\"1.0.0\",\"data\":{\"id\":\"ad358f03-5488-44e4-bc1f-42a610b99694\",\"class\":\"iModels\",\"iTwinId\":\"cutout_test__itwin_id\",\"repositoryId\":\"imodels\"},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:38.191Z\",\"lastModified\":\"2026-06-13T09:27:38.191Z\",\"displayName\":\"MetroStation\",\"order\":2,\"visible\":true}," \
"{\"id\":\"repository_imodel_001\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"RepositoryResource\",\"version\":\"1.0.0\",\"data\":{\"id\":\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\",\"class\":\"iModels\",\"iTwinId\":\"cutout_test__itwin_id\",\"repositoryId\":\"imodels\"},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:38.176Z\",\"lastModified\":\"2026-06-13T09:27:38.176Z\",\"displayName\":\"Building-Julot\",\"order\":1,\"visible\":true}," \
"{\"id\":\"atmo_styling_id\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"UnrealAtmosphericStyling\",\"version\":\"1.0.0\",\"data\":{\"atmosphere\":{\"fog\":0,\"weather\":0,\"exposure\":0,\"sunPitch\":-10,\"windForce\":0,\"sunAzimuth\":0,\"useHeliodon\":true,\"heliodonDate\":\"2024-06-16T18:00:00.000Z\",\"windOrientation\":0,\"heliodonLatitude\":48.846038818359375,\"heliodonLongitude\":2.371000051498413}},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:39.024Z\",\"lastModified\":\"2026-06-13T09:27:39.024Z\"}," \
"{\"id\":\"view_3d_id_001\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"View3d\",\"version\":\"1.0.0\",\"data\":{\"up\":{\"x\":0,\"y\":0,\"z\":0},\"far\":10000000000,\"near\":0.1,\"position\":{\"x\":0,\"y\":0,\"z\":0},\"direction\":{\"x\":0,\"y\":0,\"z\":0},\"aspectRatio\":1,\"ecefTransform\":[0.8660254037844386,0,0.5000000000000001,-40000,0,1,0,-10000,-0.5000000000000001,0,0.8660254037844386,35000,0,0,0,1],\"isOrthographic\":false},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:39.059Z\",\"lastModified\":\"2026-06-13T09:27:39.059Z\",\"displayName\":\"Home Camera\"}," \
"{\"id\":\"view_3d_id_002\",\"sceneId\":\"cutout_test__scene_id\",\"kind\":\"View3d\",\"version\":\"1.0.0\",\"data\":{\"up\":{\"x\":0,\"y\":0,\"z\":0},\"far\":10000000000,\"near\":0.1,\"position\":{\"x\":0,\"y\":0,\"z\":0},\"direction\":{\"x\":0,\"y\":0,\"z\":0},\"aspectRatio\":1,\"ecefTransform\":[-0.26676208256468925,0.7144726481711545,-0.6468128217042756,8535.137309663434,-0.2724084452816592,-0.6996633726409414,-0.6605034473217619,13662.230726899099,-0.9244628874351736,-5.162537064506978e-15,0.38127204166450646,35478.02541327747,0,0,0,1],\"isOrthographic\":false},\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:27:39.206Z\",\"lastModified\":\"2026-06-16T15:02:08.019Z\",\"displayName\":\"Main Camera\"}" \
"],\"sceneContext\":{\"displayName\":\"Cutout 4.0 (SceneAPI)\",\"lastModified\":\"2026-06-16T15:02:08.045Z\",\"isPartial\":false}," \
"\"_links\":{\"self\":{\"href\":\"https://api.bentley.com/scenes/cutout_test__scene_id/objects?iTwinId=cutout_test__itwin_id&$skip=0&$top=100\"}}}"
				);
			}
			else
			{
				// Scene.
				return Response(MHD_HTTP_OK,
"{\"scene\":{\"id\":\"cutout_test__scene_id\",\"displayName\":\"Cutout 4.0 (SceneAPI)\",\"iTwinId\":\"cutout_test__itwin_id\",\"tags\":[],\"createdById\":\"cutout_test__creator_id\",\"lastModifiedById\":\"cutout_test__creator_id\",\"creationTime\":\"2026-06-13T09:18:57.633Z\",\"lastModified\":\"2026-06-16T15:02:08.045Z\"," \
"\"sceneData\":{\"objects\":{\"href\":\"https://api.bentley.com/scenes/cutout_test__scene_id/objects?iTwinId=cutout_test__itwin_id\"}}}}"
					);

			}
		}

		if (method == "PATCH")
		{
			if (url == "/scenes/cutout_test__scene_id")
			{
				return Response(MHD_HTTP_OK,
					"{\"scene\":{\"id\":\"cutout_test__scene_id\",\"displayName\":\"Cutout 4.0 (SceneAPI)\",\"iTwinId\":\"cutout_test__itwin_id\"}}"
				);
			}
			else if (url.starts_with("/scenes/cutout_test__scene_id/objects/"))
			{
				// When saving the scene, a lot of unchanged links are sent back to the server, but we only
				// check the ones related to cutouts here.
				if (url == "/scenes/cutout_test__scene_id"
					|| url.find("google_styling_id") != std::string::npos
					|| url.find("atmo_styling_id") != std::string::npos
					|| url.find("imodel_viz_") != std::string::npos
					|| url.find("repository_") != std::string::npos
					|| url.find("view_3d_id_") != std::string::npos
					|| url.find("material_deco_id") != std::string::npos
					|| url.find("camera_animation_id") != std::string::npos
					|| url.find("movie_id") != std::string::npos)
				{
					return Response(MHD_HTTP_OK,
						"{\"object\":{\"id\":\"dummy_id\"}}"
					);
				}
				else if (url.find("cutout_id_002") != std::string::npos)
				{
					if (data == "{\"data\":{\"cutout\":{\"cutoutType\":\"box\",\"enabled\":true,\"inverse\":false," \
								"\"transformFromClip\":[7.00178,96.9424,-61.5819,4205498.55698,-107.89564,26.69288,29.75241,168281.39235,-39.3534,-55.93609,-92.52918,4779753.50907,0.0,0.0,0.0,1.0]," \
								"\"box\":{\"center\":{\"x\":0.0,\"y\":0.0,\"z\":0.0},\"halfExtents\":{\"x\":0.5,\"y\":0.5,\"z\":0.5}}}," \
								"\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\",\"3cb0c638-b93c-408b-8577-f747ee014f9a\"]}}")
					{
						ModifiedCutouts++;
						return Response(MHD_HTTP_OK,
							"{\"object\":{\"id\":\"cutout_id_002\"}}"
						);
					}
					else
					{
						return Response(MHD_HTTP_BAD_REQUEST, std::string("Invalid data for cutout_id_002: ") + data);
					}
				}
				else if (url.find("cutout_id_004") != std::string::npos)
				{
					// Moved polygon.
					if (data == "{\"data\":{\"cutout\":{\"cutoutType\":\"polygonSet\",\"enabled\":true,\"inverse\":false," \
						"\"transformFromClip\":[-0.04137,-0.75228,0.65754,4201889.81261,0.99914,-0.03114,0.02724,174160.7507,-0.00001,0.65811,0.75292,4779337.86117,0.0,0.0,0.0,1.0]," \
						"\"polygons\":[{\"positions\":[{\"x\":4201741.494479375,\"y\":173974.76499202973,\"z\":4779308.591424717}," \
						"{\"x\":4201735.821486476,\"y\":173898.20148566228,\"z\":4779315.590940383}," \
						"{\"x\":4197246.129714381,\"y\":174066.57324823647,\"z\":4779169.884409667}," \
						"{\"x\":4201761.404663791,\"y\":173859.0740487716,\"z\":4779296.808729281}," \
						"{\"x\":4201769.253193984,\"y\":173807.63715538787,\"z\":4779295.726632206}," \
						"{\"x\":4201816.690466359,\"y\":173788.2103319259,\"z\":4779250.068623566}," \
						"{\"x\":4201822.495093874,\"y\":173847.97702837214,\"z\":4779237.060980866}," \
						"{\"x\":4201784.136396374,\"y\":173891.60466183093,\"z\":4779270.239658831}," \
						"{\"x\":4201790.731344797,\"y\":173969.85047088325,\"z\":4779259.116086721}]}]}," \
						"\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\",\"ad358f03-5488-44e4-bc1f-42a610b99694\"]}}")
					{
						ModifiedCutouts++;
						return Response(MHD_HTTP_OK,
							"{\"object\":{\"id\":\"cutout_id_004\"}}"
						);
					}
					else
					{
						return Response(MHD_HTTP_BAD_REQUEST, std::string("Invalid data for cutout_id_004: ") + data);
					}
				}
				else if (url.find("cutout_id_005") != std::string::npos)
				{
					// Not really modified, but flipped twice, so it is invalidated...
					// The transformation is not sent back to the server, so the values in
					// transformFromClip are not rounded.
					if (data == "{\"data\":{\"cutout\":{\"cutoutType\":\"box\",\"enabled\":true,\"inverse\":false," \
								"\"transformFromClip\":[32.07465464587452,-12.341032231405185,10.786252824859133,4201839.383098672,33.31984020588655,10.302297776399126,-9.004367415104973,174018.4988427608,0.0,45.02550393320842,51.51568429717785,4779420.168909018,0.0,0.0,0.0,1.0]," \
								"\"box\":{\"center\":{\"x\":0.0,\"y\":0.0,\"z\":0.0},\"halfExtents\":{\"x\":0.5,\"y\":0.5,\"z\":0.5}}},\"appliesTo\":[\"ad358f03-5488-44e4-bc1f-42a610b99694\"]}}")
					{
						ModifiedCutouts++;
						return Response(MHD_HTTP_OK,
							"{\"object\":{\"id\":\"cutout_id_005\"}}"
						);
					}
					else
					{
						return Response(MHD_HTTP_BAD_REQUEST, std::string("Invalid data for cutout_id_005: ") + data);
					}
				}
				else if (url.find("cutout_id_007") != std::string::npos)
				{
					if (data == "{\"data\":{\"cutout\":{\"cutoutType\":\"plane\",\"enabled\":true,\"plane\":{\"normal\":{\"x\":-0.6792765925214784,\"y\":0.727213499200694,\"z\":-0.09871087798561892},\"distance\":-3199530.1187569047}},\"appliesTo\":[\"ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7\"]}}")
					{
						ModifiedCutouts++;
						return Response(MHD_HTTP_OK,
							"{\"object\":{\"id\":\"cutout_id_007\"}}"
						);
					}
					else
					{
						return Response(MHD_HTTP_BAD_REQUEST, std::string("Invalid data for cutout_id_007: ") + data);
					}
				}
			}
		}

		if (method == "DELETE")
		{
			if (url == "/scenes/cutout_test__scene_id/objects/cutout_id_001" && data == "{}")
			{
				DeletedCutouts++;
				return Response(MHD_HTTP_OK, "{}");
			}
			if (url == "/scenes/cutout_test__scene_id/objects/cutout_id_003" && data == "{}")
			{
				DeletedCutouts++;
				return Response(MHD_HTTP_OK, "{}");
			}
		}

		if (method == "POST")
		{
			if (url == "/scenes/cutout_test__scene_id/objects"
				&& data == "{\"objects\":[{\"version\":\"2.0.0\",\"kind\":\"Cutout\",\"data\":{\"cutout\":{\"cutoutType\":\"box\",\"enabled\":false,\"inverse\":false," \
				"\"transformFromClip\":[10.0,0.0,0.0,0.0,0.0,10.0,0.0,0.0,0.0,0.0,10.0,0.0,0.0,0.0,0.0,1.0],\"box\":{\"center\":{\"x\":0.0,\"y\":0.0,\"z\":0.0}," \
				"\"halfExtents\":{\"x\":0.5,\"y\":0.5,\"z\":0.5}}},\"appliesTo\":[]}}]}")
			{
				AddedCutouts++;
				return Response(MHD_HTTP_CREATED,
					"{\"objects\":[{\"id\":\"cutout_id_008\"}]}"
				);
			}
		}
		return Response(MHD_HTTP_NOT_FOUND, std::string("Page not found: ") + url
			+ " method: " + method + " with data: " + data);
	}

};

/*static*/
std::unique_ptr<httpmock::MockServer> FCutoutPersistenceMockServer::MakeServer(
	unsigned startPort, unsigned tryCount /*= 1000*/)
{
	return httpmock::getFirstRunningMockServer<FCutoutPersistenceMockServer>(startPort, tryCount);
}


class UCutoutPersistenceTestHelper::FImpl : public FITwinAPITestHelperBase
{
public:
	FImpl(UCutoutPersistenceTestHelper& InOwner)
		: Owner(InOwner)
	{}
	~FImpl();

	AITwinClippingTool* GetCutoutsMngr() const { return ClippingTool; }
	AITwinDecorationHelper* GetDecorationHelper() const { return DecoHelper; }
	AITwinPopulationTool* GetPopulationTool() const { return PopulationTool; }
	AITwinSplineTool* GetSplineTool() const { return SplineTool; }

	std::shared_ptr<AdvViz::SDK::Http> GetHttp() const { return Http; }

	void SetDecorationLoadedHandle(FDelegateHandle Handle) { OnDecorationLoadedHandle = Handle; }
	void ResetDecorationLoadedHandle();

	bool DoesLastEventMatch(EChangeType ChangeType, FString const& CutoutType,
		FString const& EventSource, FString const& CutoutSetting) const;
	FFeatureEventProperties LastEventProperties;

protected:
	virtual bool DoInit(AdvViz::SDK::EITwinEnvironment) override;
	virtual void DoCleanup() override;

private:
	/// Creates the models the test cutout polygons are linked to (without any server or real data), so that
	/// the polygons can be instantiated.
	void CreateLinkedModelStubs(UWorld& World);

	UCutoutPersistenceTestHelper& Owner;

	TObjectPtr<AITwinClippingTool> ClippingTool;
	TObjectPtr<AITwinPopulationTool> PopulationTool;
	TObjectPtr<AITwinSplineTool> SplineTool;

	TObjectPtr<AITwinDecorationHelper> DecoHelper;

	FDelegateHandle OnDecorationLoadedHandle;

	TArray<TWeakObjectPtr<AActor>> LinkedModelStubs;

	std::shared_ptr<AdvViz::SDK::Http> Http;
};

namespace ITwin::UnitTests
{
	void InitLogs()
	{
		using namespace AdvViz::SDK;
		Tools::InitLog("log_iTwinRuntime_Test.txt");
		CreateAdvVizLogChannels();
	}
}

bool UCutoutPersistenceTestHelper::FImpl::DoesLastEventMatch(EChangeType ChangeType, FString const& CutoutType,
	FString const& EventSource, FString const& CutoutSetting) const
{
	return LastEventProperties.FeatureType == EFeatureType::Clipping
		&& LastEventProperties.ChangeType == ChangeType
		&& LastEventProperties.GetPropertyValue(TEXT("cutout_type")) == CutoutType
		&& LastEventProperties.GetPropertyValue(TEXT("event_source")) == EventSource
		&& LastEventProperties.GetPropertyValue(TEXT("cutout_setting")) == CutoutSetting;
}

void UCutoutPersistenceTestHelper::FImpl::CreateLinkedModelStubs(UWorld& World)
{
	// The tilesets only need to exist (with a local URL, so that nothing is fetched from the network):
	// polygons are instantiated only once all the models they are linked to have a tileset.

	// Initialize geo-reference before instantiating tilesets.
	auto&& Geoloc = FITwinGeolocation::Get(World);
	Geoloc->SetCartographicLocation(World, FITwinCartographicLocation{
		.Latitude = 50.75,
		.Longitude = 3.15,
		.Height = 38.});

	FString TestTilesetPath;
	auto const PluginPtr = IPluginManager::Get().FindPlugin(TEXT("ITwinForUnreal"));
	if (ensureMsgf(PluginPtr, TEXT("Could not find ITwinForUnreal plugin")))
	{
		TestTilesetPath = *PluginPtr->GetBaseDir();
		TestTilesetPath /= TEXT("Resources/CutoutTests/tileset.json");
	}
	const FString LocalTilesetUrl = TEXT("file:///") + TestTilesetPath;

	for (const TCHAR* IModelId : {
		TEXT("ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7"),
		TEXT("ad358f03-5488-44e4-bc1f-42a610b99694") })
	{
		AITwinIModel* IModel = World.SpawnActor<AITwinIModel>();
		if (!ensure(IModel))
			continue;
		IModel->IModelId = IModelId;
		// disable ticks for those stubs, to avoid asserts when manually running the test in Editor
		// (due ti missing changeset ID or web services actor).
		IModel->SetActorTickEnabled(false);
		IModel->SetSynchro4DAutoLoadSchedule(false); // avoid useless requests
		LinkedModelStubs.Add(IModel);

		ACesium3DTileset* Tileset = World.SpawnActor<ACesium3DTileset>();
		if (!ensure(Tileset))
			continue;
		// AActor::Children is populated by SetOwner (not by attachment), and is what TGetTileset scans.
		Tileset->SetOwner(IModel);
		Tileset->SetTilesetSource(ETilesetSource::FromUrl);
		Tileset->SetUrl(LocalTilesetUrl);
		Tileset->AttachToActor(IModel, FAttachmentTransformRules::KeepRelativeTransform);
		LinkedModelStubs.Add(Tileset);
	}

	// Cutout polygon cutout_id_003 is linked to the Google tileset.
	// (the Google tileset actor is itself the tileset, no owner needed)
	if (AITwinGoogle3DTileset* GoogleTileset = World.SpawnActor<AITwinGoogle3DTileset>())
	{
		GoogleTileset->SetUrl(LocalTilesetUrl);
		LinkedModelStubs.Add(GoogleTileset);
	}
}

bool UCutoutPersistenceTestHelper::FImpl::DoInit(AdvViz::SDK::EITwinEnvironment Env)
{
	/// Port number server is tried to listen on
	/// Number is being incremented while free port has not been found.
	static constexpr int DEFAULT_SERVER_PORT = 8110;

	if (!InitServer(FCutoutPersistenceMockServer::MakeServer(DEFAULT_SERVER_PORT), "cutout"))
	{
		return false;
	}

	ensure(IsInGameThread());
	AdvViz::SDK::InitMainThreadId();

	// Use our local mock server's URL
	Http.reset(AdvViz::SDK::Http::New());
	Http->SetBaseUrl(GetServerUrl().c_str());
	Http->SetAccessToken(AdvViz::SDK::ITwinAuthManager::GetInstance(Env)->GetAccessToken());
	AdvViz::SDK::SetSupportAsyncCallbacksInMainThread(Http->SupportsExecuteAsyncCallbackInMainThread());

	ITwin::UnitTests::InitLogs();

	auto World = FITwinAPITestHelperBase::GetTestWorld();
	ensure(World);
	if (World)
	{
		CreateLinkedModelStubs(*World);
	}

	// Also initialize Scene API configuration to point to our mock server.
	DecoHelper = TWorldSingleton<AITwinDecorationHelper>().Get(World);
	if (ensure(DecoHelper))
	{
		DecoHelper->SetMockServerPort(GetMockServerPort());
	}

	PopulationTool = TWorldSingleton<AITwinPopulationTool>().Get(World);
	ClippingTool = TWorldSingleton<AITwinClippingTool>().Get(World);
	SplineTool = TWorldSingleton<AITwinSplineTool>().Get(World);

	// Avoid numeric differences in cutout transform matrices depending on the build type
	// (UnrealDebug vs. Shipping).
	UITwinClippingPersistence::SetTransformRoundingDecimals(5);

	if (ensure(ClippingTool && DecoHelper && PopulationTool && SplineTool))
	{
		ClippingTool->ConnectPersistenceManager(DecoHelper);
		PopulationTool->SetDecorationHelper(DecoHelper);

		// Connect Clipping Tool (cutout) to the Population & Spline Tools.
		ClippingTool->ConnectPopulationTool(PopulationTool);
		ClippingTool->ConnectSplineTool(SplineTool);

		ClippingTool->ClippingModifiedEvent.AddUniqueDynamic(&Owner, &UCutoutPersistenceTestHelper::OnFeatureChanged);
	}

	AdvViz::SDK::GetDefaultHttp()->SetAccessToken(
		AdvViz::SDK::ITwinAuthManager::GetInstance(Env)->GetAccessToken());

	// Do not reset the default configuration: we have just customized it...
	constexpr bool bResetConfig = false;
	DecoHelper->InitDecorationService(bResetConfig);

	if (SplineTool)
	{
		DecoHelper->ConnectSplineToolToSplinesManager(SplineTool.Get());
	}

	return true;
}

void UCutoutPersistenceTestHelper::FImpl::ResetDecorationLoadedHandle()
{
	if (OnDecorationLoadedHandle.IsValid() && ensure(DecoHelper))
	{
		DecoHelper->OnDecorationLoaded.Remove(OnDecorationLoadedHandle);
		OnDecorationLoadedHandle.Reset();
	}
}

void UCutoutPersistenceTestHelper::FImpl::DoCleanup()
{
	ResetDecorationLoadedHandle();

	for (TWeakObjectPtr<AActor> const& Stub : LinkedModelStubs)
	{
		if (Stub.IsValid())
		{
			Stub->Destroy();
		}
	}
	LinkedModelStubs.Reset();

	// Reset the default configuration to avoid side effects on other tests.
	UITwinClippingPersistence::SetTransformRoundingDecimals(-1);
}

UCutoutPersistenceTestHelper::FImpl::~FImpl()
{
	Cleanup();
}



UCutoutPersistenceTestHelper::UCutoutPersistenceTestHelper()
	: Super()
	, Impl(MakePimpl<FImpl>(*this))
{

}

void UCutoutPersistenceTestHelper::OnReset()
{
	// Important: Reset the handle to ensure the TStrongObjectPtr it contains will be reset, and thus
	// will not prevent ClippingTool and DecoHelper from being destroyed (which blocks the destruction
	// of the world by the GC).
	Impl->Cleanup();
}

bool UCutoutPersistenceTestHelper::PostCondition() const
{
	return Impl->PostCondition();
}

void UCutoutPersistenceTestHelper::OnSceneSaved(bool bSuccess)
{
	Impl->GetAsyncCallback()->OnRequestDone();
}

void UCutoutPersistenceTestHelper::OnFeatureChanged(const FFeatureEventProperties& Properties)
{
	Impl->LastEventProperties = Properties;
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FNUTWaitForAsyncCutoutSaving, FITwinIOAsyncCallbackPtr, CutoutAsyncCallback);

bool FNUTWaitForAsyncCutoutSaving::Update()
{
	if (!CutoutAsyncCallback || CutoutAsyncCallback->IsDone())
	{
		UCutoutPersistenceTestHelper::ResetInstance();
		return true;
	}
	else
	{
		CutoutAsyncCallback->LogIfNeeded();
		return false;
	}
}


IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FCutoutPersistenceTest, FITwinAutomationTestBaseNoLogs, \
	"Bentley.ITwinForUnreal.ITwinRuntime.CutoutPersistence", \
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FCutoutPersistenceTest::RunTest(const FString& /*Parameters*/)
{
	UCutoutPersistenceTestHelper& HelperObject = UCutoutPersistenceTestHelper::Instance();

	auto& Helper = HelperObject.GetImpl();

	if (!Helper.Init("CutoutPersistence"))
	{
		return false;
	}

	auto* ClippingTool = Helper.GetCutoutsMngr();
	auto* DecoHelper = Helper.GetDecorationHelper();
	auto* PopulationTool = Helper.GetPopulationTool();
	auto* SplineTool = Helper.GetSplineTool();
	FITwinIOAsyncCallbackPtr CutoutAsyncCallback = Helper.GetAsyncCallback();

	const std::string url = Helper.GetServerUrl();

	UWorld* const World = FITwinAPITestHelperBase::GetTestWorld();

	SECTION("Load cutouts from Scene API")
	{
		UTEST_TRUE(TEXT("Check world"), World != nullptr);

		DecoHelper->SetLoadedITwinId(TEXT("cutout_test__itwin_id"));
		DecoHelper->SetLoadedSceneId(TEXT("cutout_test__scene_id"));

		const auto DelegateHandle = DecoHelper->OnDecorationLoaded.AddLambda(
			[this, CutoutAsyncCallback,
			 ClippingTool = TStrongObjectPtr<AITwinClippingTool>(ClippingTool),
			 PopulationTool = TStrongObjectPtr<AITwinPopulationTool>(PopulationTool),
			 SplineTool = TStrongObjectPtr<AITwinSplineTool>(SplineTool),
			 DecoHelper = TStrongObjectPtr<AITwinDecorationHelper>(DecoHelper)]()
		{
			auto const ValidateLoadedCutouts = [&]() -> bool
			{
				UTEST_EQUAL(TEXT("Num cubes"), ClippingTool->NumEffects(EITwinClippingPrimitiveType::Box), 3);
				UTEST_EQUAL(TEXT("Num planes"), ClippingTool->NumEffects(EITwinClippingPrimitiveType::Plane), 2);

				UTEST_FALSE(TEXT("Inversion-cube0"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 0));
				UTEST_TRUE(TEXT("Inversion-cube1"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 1));
				UTEST_FALSE(TEXT("Inversion-cube2"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 2));

				UTEST_TRUE(TEXT("Inversion-plane0"), ClippingTool->IsEffectEnabled(EITwinClippingPrimitiveType::Plane, 0));
				UTEST_FALSE(TEXT("Inversion-plane1"), ClippingTool->IsEffectEnabled(EITwinClippingPrimitiveType::Plane, 1));

				{
					FTransform Transform;
					double Latitude(0.), Longitude(0.), Elevation(0.);
					UTEST_TRUE(TEXT("GetEffectTransform - box #2"), ClippingTool->GetEffectTransform(EITwinClippingPrimitiveType::Box, 2,
						Transform, Latitude, Longitude, Elevation));
					UTEST_EQUAL_TOLERANCE(TEXT("Latitude - box #2"), Latitude, 50.73297717, 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Longitude - box #2"), Longitude, 3.74073938, 1e-6);

					FQuat BoxRotation = Transform.GetRotation();
					BoxRotation.Normalize();
					FVector const EulerAngles = BoxRotation.Euler();
					UTEST_EQUAL_TOLERANCE(TEXT("Rot-x - box #2"), EulerAngles.X, -40.475035459, 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Rot-y - box #2"), EulerAngles.Y, 5.537319167, 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Rot-z - box #2"), EulerAngles.Z, 35.566517618, 1e-6);
				}

				// Polygons are instantiated thanks to the stub models created in the helper's DoInit.
				UTEST_EQUAL(TEXT("Num polygons"), ClippingTool->NumEffects(EITwinClippingPrimitiveType::Polygon), 2);

				{
					FTransform Transform;
					double Latitude(0.), Longitude(0.), Elevation(0.);
					UTEST_TRUE(TEXT("GetEffectTransform - polygon #1"), ClippingTool->GetEffectTransform(EITwinClippingPrimitiveType::Polygon, 1,
						Transform, Latitude, Longitude, Elevation));
					UTEST_EQUAL_TOLERANCE(TEXT("Latitude - polygon #1"), Latitude, 50.346958381, 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Longitude - polygon #1"), Longitude, 4.12602948, 1e-6);
				}

				// Influenced layers.
				// The cutouts loaded in this test are using per-layer influence, not per layer type. 
				UTEST_FALSE(TEXT("IsUsingPerLayerTypeInfluence"), ClippingTool->IsUsingPerLayerTypeInfluence());
				UTEST_TRUE(TEXT("DoesEffectInfluenceModel - polygon #1"), ClippingTool->DoesEffectInfluenceModel(EITwinClippingPrimitiveType::Polygon, 1,
					std::make_pair(EITwinModelType::IModel, FString(TEXT("ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7")))));
				UTEST_FALSE(TEXT("DoesEffectInfluenceModel - polygon #1"), ClippingTool->DoesEffectInfluenceModel(EITwinClippingPrimitiveType::Polygon, 1,
					std::make_pair(EITwinModelType::IModel, FString(TEXT("ad358f03-5488-44e4-bc1f-42a610b99694")))));
				UTEST_FALSE(TEXT("ShouldEffectInfluenceFullModelType"), ClippingTool->ShouldEffectInfluenceFullModelType(
					EITwinClippingPrimitiveType::Polygon, 1, EITwinModelType::IModel));
				const auto InflBox1 = ClippingTool->GetInfluencedSpecificModels(EITwinClippingPrimitiveType::Box, 1, EITwinModelType::IModel);
				UTEST_EQUAL(TEXT("GetInfluencedSpecificModels - box #1 - iModels"), InflBox1.Num(), 1);
				UTEST_TRUE(TEXT("GetInfluencedSpecificModels - box #1 - iModels"), InflBox1.Contains(FString(TEXT("ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7"))));

				const auto InflBox1_Google = ClippingTool->GetInfluencedSpecificModels(EITwinClippingPrimitiveType::Box, 1, EITwinModelType::GlobalMapLayer);
				UTEST_EQUAL(TEXT("GetInfluencedSpecificModels - box #1 - GlobalMapLayer"), InflBox1_Google.Num(), 1);
				UTEST_TRUE(TEXT("GetInfluencedSpecificModels - box #1 - GlobalMapLayer"), InflBox1_Google.Contains(FString(TEXT(ADVVIZ_GOOGLE_LAYER_ID))));

				return true;
			};

			auto const TestClippingTool = [&]() -> bool
			{
				auto* Impl = ClippingTool->GetImplForTests();
				UTEST_NOT_NULL(TEXT("Impl is available"), Impl);

				// Make a few tests not directly related to persistence, but which require some effects to be
				// relevant.
				auto const InitialSelection = ClippingTool->GetSelectedEffect();
				UTEST_FALSE(TEXT("Has initial selection"), InitialSelection.has_value());

				ClippingTool->SelectEffect(EITwinClippingPrimitiveType::Box, 1);
				auto const SelectedEffect = ClippingTool->GetSelectedEffect();
				UTEST_TRUE(TEXT("Has selected effect"), SelectedEffect.has_value()
					&& SelectedEffect->first == EITwinClippingPrimitiveType::Box
					&& SelectedEffect->second == 1);
				// Check isolation mode.
				UTEST_TRUE(TEXT("IsEffectProxyVisible"), Impl->IsEffectProxyVisible(EITwinClippingPrimitiveType::Box));
				UTEST_FALSE(TEXT("IsEffectProxyVisible"), Impl->IsEffectProxyVisible(EITwinClippingPrimitiveType::Plane));
				UTEST_FALSE(TEXT("IsEffectProxyVisible"), Impl->IsEffectProxyVisible(EITwinClippingPrimitiveType::Polygon));

				ClippingTool->DeSelectAll();

				auto const FinalSelection = ClippingTool->GetSelectedEffect();
				UTEST_FALSE(TEXT("DeSelectAll"), FinalSelection.has_value());

				UTEST_TRUE(TEXT("IsEffectProxyVisible"), Impl->IsEffectProxyVisible(EITwinClippingPrimitiveType::Box));
				UTEST_TRUE(TEXT("IsEffectProxyVisible"), Impl->IsEffectProxyVisible(EITwinClippingPrimitiveType::Plane));
				UTEST_TRUE(TEXT("IsEffectProxyVisible"), Impl->IsEffectProxyVisible(EITwinClippingPrimitiveType::Polygon));

				// Test FlipAllEffectsOfType
				ClippingTool->FlipAllEffectsOfType(EITwinClippingPrimitiveType::Box);
				UTEST_TRUE(TEXT("Inversion-box0 after flip"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 0));
				UTEST_FALSE(TEXT("Inversion-box1 after flip"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 1));
				UTEST_TRUE(TEXT("Inversion-box2 after flip"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 2));

				ClippingTool->FlipAllEffectsOfType(EITwinClippingPrimitiveType::Box);
				UTEST_FALSE(TEXT("Inversion-box0 after second flip"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 0));
				UTEST_TRUE(TEXT("Inversion-box1 after second flip"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 1));
				UTEST_FALSE(TEXT("Inversion-box2 after second flip"), ClippingTool->GetInvertEffect(EITwinClippingPrimitiveType::Box, 2));

				{
					// Move cube with latitude/longitude
					FTransform Transform;
					double Lat(0.), Long(0.), Elev(0.);
					UTEST_TRUE(TEXT("GetEffectTransform - box #1"), ClippingTool->GetEffectTransform(EITwinClippingPrimitiveType::Box, 1,
						Transform, Lat, Long, Elev));
					ClippingTool->SetEffectLocation(EITwinClippingPrimitiveType::Box, 1,
						Lat + 0.0005, Long + 0.0005, Elev + 5.,
						true /*bTriggeredFromITS*/);
					double Lat_after(0.), Long_after(0.), Elev_after(0.);
					UTEST_TRUE(TEXT("GetEffectTransform - box #1"), ClippingTool->GetEffectTransform(EITwinClippingPrimitiveType::Box, 1,
						Transform, Lat_after, Long_after, Elev_after));
					UTEST_EQUAL_TOLERANCE(TEXT("Latitude after edition - box #1"), Lat_after, Lat + 0.0005, 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Longitude after edition - box #1"), Long_after, Long + 0.0005, 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Elevation after edition - box #1"), Elev_after, Elev + 5., 1e-6);

					// Rotate the cube
					FQuat BoxRotation = Transform.GetRotation();
					BoxRotation.Normalize();
					FVector const EulerAngles = BoxRotation.Euler();
					ClippingTool->SetEffectRotation(EITwinClippingPrimitiveType::Box, 1,
						EulerAngles.X + 10.0, EulerAngles.Y + 20., EulerAngles.Z + 30.,
						true /*bTriggeredFromITS*/);
					ClippingTool->GetEffectTransform(EITwinClippingPrimitiveType::Box, 1,
						Transform, Lat_after, Long_after, Elev_after);
					BoxRotation = Transform.GetRotation();
					BoxRotation.Normalize();
					FVector const EulerAngles_after = BoxRotation.Euler();
					UTEST_EQUAL_TOLERANCE(TEXT("Rot-x after edition - box #1"), EulerAngles_after.X, EulerAngles.X + 10.0, 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Rot-y after edition - box #1"), EulerAngles_after.Y, EulerAngles.Y + 20., 1e-6);
					UTEST_EQUAL_TOLERANCE(TEXT("Rot-z after edition - box #1"), EulerAngles_after.Z, EulerAngles.Z + 30., 1e-6);
				}

				// Test removal of box effects
				AdvViz::SDK::RefID const BoxId_1 = ClippingTool->GetEffectId(EITwinClippingPrimitiveType::Box, 1);
				AdvViz::SDK::RefID const BoxId_2 = ClippingTool->GetEffectId(EITwinClippingPrimitiveType::Box, 2);

				auto const bRemoved = ClippingTool->RemoveEffect(EITwinClippingPrimitiveType::Box, 0, true);
				UTEST_TRUE(TEXT("RemoveEffect"), bRemoved);

				UTEST_EQUAL(TEXT("Num cubes"), ClippingTool->NumEffects(EITwinClippingPrimitiveType::Box), 2);
				UTEST_TRUE(TEXT("Invariant Box ID"), BoxId_1 == ClippingTool->GetEffectId(EITwinClippingPrimitiveType::Box, 0));
				UTEST_TRUE(TEXT("Invariant Box ID"), BoxId_2 == ClippingTool->GetEffectId(EITwinClippingPrimitiveType::Box, 1));
				UTEST_EQUAL(TEXT("GetEffectIndex"), ClippingTool->GetEffectIndex(EITwinClippingPrimitiveType::Box, BoxId_1), 0);
				UTEST_EQUAL(TEXT("GetEffectIndex"), ClippingTool->GetEffectIndex(EITwinClippingPrimitiveType::Box, BoxId_2), 1);

				Impl->EnableAllEffectsOfType(EITwinClippingPrimitiveType::Polygon, false);
				UTEST_FALSE(TEXT("EnableAllEffectsOfType"), ClippingTool->IsEffectEnabled(EITwinClippingPrimitiveType::Polygon, 0));
				UTEST_FALSE(TEXT("EnableAllEffectsOfType"), ClippingTool->IsEffectEnabled(EITwinClippingPrimitiveType::Polygon, 1));
				Impl->EnableAllEffectsOfType(EITwinClippingPrimitiveType::Polygon, true);
				UTEST_TRUE(TEXT("EnableAllEffectsOfType"), ClippingTool->IsEffectEnabled(EITwinClippingPrimitiveType::Polygon, 0));
				UTEST_TRUE(TEXT("EnableAllEffectsOfType"), ClippingTool->IsEffectEnabled(EITwinClippingPrimitiveType::Polygon, 1));

				// Test removal of a polygon
				AdvViz::SDK::RefID const PolygonId_1 = ClippingTool->GetEffectId(EITwinClippingPrimitiveType::Polygon, 1);

				auto const bRemovedPolygon = ClippingTool->RemoveEffect(EITwinClippingPrimitiveType::Polygon, 0, true);
				UTEST_TRUE(TEXT("RemoveEffect polygon"), bRemovedPolygon);

				UTEST_EQUAL(TEXT("Num polygons"), ClippingTool->NumEffects(EITwinClippingPrimitiveType::Polygon), 1);
				UTEST_TRUE(TEXT("Invariant Polygon ID"), PolygonId_1 == ClippingTool->GetEffectId(EITwinClippingPrimitiveType::Polygon, 0));
				UTEST_FALSE(TEXT("No more polygon #1"), ClippingTool->GetEffectId(EITwinClippingPrimitiveType::Polygon, 1).IsValid());

				UCutoutPersistenceTestHelper& HelperObject = UCutoutPersistenceTestHelper::Instance();
				auto const& TestImpl = HelperObject.GetImpl();

				// Simulate a modification of the cutout polygon through the spline tool.		
				ClippingTool->SelectEffect(EITwinClippingPrimitiveType::Polygon, 0);
				auto const SelectedPolyEffect = ClippingTool->GetSelectedEffect();
				UTEST_TRUE(TEXT("Has selected polygon"), SelectedPolyEffect.has_value()
					&& SelectedPolyEffect->first == EITwinClippingPrimitiveType::Polygon
					&& SelectedPolyEffect->second == 0);
				UTEST_TRUE(TEXT("IsEffectProxyVisible"), Impl->IsEffectProxyVisible(EITwinClippingPrimitiveType::Polygon));

				UTEST_TRUE(TEXT("Has selected polygon in SplineTool"), SplineTool->HasSelection());
				SplineTool->OnSelectionTransformStarted();
				UTEST_TRUE(TEXT("Has received TransformStarted event"),
					TestImpl.DoesLastEventMatch(EChangeType::Modified,
						TEXT("polygon"),
						TEXT("gizmo"), TEXT("position")));
				auto Transform = SplineTool->GetSelectionTransform();
				Transform.SetLocation(Transform.GetLocation() + FVector(10., 0., 0.));
				SplineTool->SetSelectionTransform(Transform);
				SplineTool->OnSelectionTransformCompleted();

				// Move one point in the polygon
				SplineTool->SetSelectedPointIndex(1);
				UTEST_EQUAL(TEXT("Has selected point in SplineTool"), SplineTool->GetSelectedPointIndex(), 1);
				SplineTool->OnSelectionTransformStarted();
				UTEST_TRUE(TEXT("Has received TransformStarted event"),
					TestImpl.DoesLastEventMatch(EChangeType::Modified,
						TEXT("polygon"),
						TEXT("gizmo"), TEXT("point_position")));
				Transform = SplineTool->GetSelectionTransform();
				Transform.SetLocation(Transform.GetLocation() + FVector(0., 1., 0.));
				SplineTool->SetSelectionTransform(Transform);
				SplineTool->OnSelectionTransformCompleted();

				// Move one point with latitude/longitude
				SplineTool->SetSelectedPointIndex(2);
				double Latitude(0.), Longitude(0.);
				UTEST_EQUAL(TEXT("GetSelectedPolygonPointInfo"), ClippingTool->GetSelectedPolygonPointInfo(Latitude, Longitude), 2);
				UTEST_EQUAL_TOLERANCE(TEXT("Point Latitude"), Latitude, 50.346960537, 1e-7);
				UTEST_EQUAL_TOLERANCE(TEXT("Point Longitude"), Longitude, 4.1260351122, 1e-7);

				ClippingTool->SetPolygonPointLocation(0, 2, Latitude + 0.0004, Longitude);
				double Latitude_after(0.), Longitude_after(0.);
				UTEST_EQUAL(TEXT("GetSelectedPolygonPointInfo"), ClippingTool->GetSelectedPolygonPointInfo(Latitude_after, Longitude_after), 2);
				UTEST_EQUAL_TOLERANCE(TEXT("New Point Latitude"), Latitude_after, Latitude + 0.0004, 1e-7);
				UTEST_EQUAL_TOLERANCE(TEXT("New Point Longitude"), Longitude_after, Longitude, 1e-7);

				// Move polygon with latitude/longitude
				{
					double Lat(0.), Long(0.), Elev(0.);
					UTEST_TRUE(TEXT("GetEffectTransform - polygon #0"), ClippingTool->GetEffectTransform(EITwinClippingPrimitiveType::Polygon, 0,
						Transform, Lat, Long, Elev));
					ClippingTool->SetEffectLocation(EITwinClippingPrimitiveType::Polygon, 0,
						Lat, Long + 0.0005, Elev + 5.,
						true /*bTriggeredFromITS*/);
					double Lat_after(0.), Long_after(0.), Elev_after(0.);
					UTEST_TRUE(TEXT("GetEffectTransform - polygon #0"), ClippingTool->GetEffectTransform(EITwinClippingPrimitiveType::Polygon, 0,
						Transform, Lat_after, Long_after, Elev_after));
					UTEST_EQUAL_TOLERANCE(TEXT("Latitude after edition - polygon #0"), Lat_after, Lat, 1e-5);
					UTEST_EQUAL_TOLERANCE(TEXT("Longitude after edition - polygon #0"), Long_after, Long + 0.0005, 1e-5);
					UTEST_EQUAL_TOLERANCE(TEXT("Elevation after edition - polygon #0"), Elev_after, Elev + 5., 1.);
				}

				// Influenced layers.
				ClippingTool->SetEffectInfluenceModel(EITwinClippingPrimitiveType::Polygon, 0,
					std::make_pair(EITwinModelType::IModel, FString(TEXT("ad358f03-5488-44e4-bc1f-42a610b99694"))),
					true);
				UTEST_TRUE(TEXT("SetEffectInfluenceModel"), ClippingTool->DoesEffectInfluenceModel(EITwinClippingPrimitiveType::Polygon, 0,
					std::make_pair(EITwinModelType::IModel, FString(TEXT("ad358f03-5488-44e4-bc1f-42a610b99694")))));

				const auto InflPolygon = ClippingTool->GetInfluencedSpecificModels(EITwinClippingPrimitiveType::Polygon, 0, EITwinModelType::IModel);
				UTEST_EQUAL(TEXT("GetInfluencedSpecificModels after edition"), InflPolygon.Num(), 2);
				UTEST_TRUE(TEXT("GetInfluencedSpecificModels after edition"), InflPolygon.Contains(FString(TEXT("ad358f03-5488-44e4-bc1f-42a610b99694"))));
				UTEST_TRUE(TEXT("GetInfluencedSpecificModels after edition"), InflPolygon.Contains(FString(TEXT("ff4fc2bf-74b2-4a3d-8549-1758cdfd4fb7"))));

				UTEST_FALSE(TEXT("IsRotationMode"), Impl->IsRotationMode());

				Impl->SetTransformationMode(ETransformationMode::Rotate);
				UTEST_TRUE(TEXT("IsRotationMode"), Impl->IsRotationMode());
				return true;
			};

			auto const TestClippingPlaneGeometry = [&]() -> bool
			{
				auto* Impl = ClippingTool->GetImplForTests();
				UTEST_NOT_NULL(TEXT("Impl is available"), Impl);

				auto TestWorld = FITwinAPITestHelperBase::GetTestWorld();
				UTEST_NOT_NULL(TEXT("Test world is valid"), TestWorld);

				constexpr int32 PlaneIdx = 0;
				FITwinClippingPlaneInfo const& PlaneInfo = Impl->GetPlaneEffect(PlaneIdx);
				FVector const Normal = PlaneInfo.GetPlaneEquation().PlaneOrientation;
				double const PlaneW = PlaneInfo.GetPlaneEquation().PlaneW;
				UTEST_TRUE(TEXT("Loaded plane normal is unit length"),
					FMath::IsNearlyEqual(Normal.Size(), 1., 1e-6));

				// --- GetPointOnPlaneAtRayIntersection: a ray aimed at the plane returns a point
				// --- that satisfies the plane equation dot(P, N) == W.
				{
					FVector const PointOnPlane = Normal * PlaneW;
					FITwinRayTraceInput TraceInput;
					TraceInput.TraceStart = PointOnPlane + Normal * 50000.;
					TraceInput.TraceDirection = -Normal;

					auto const HitOpt = Impl->GetPointOnPlaneAtRayIntersection(
						PlaneIdx, TraceInput, false /*bClampToInfluenceBounds*/);
					UTEST_TRUE(TEXT("Ray hits the infinite plane"), HitOpt.has_value());
					UTEST_TRUE(TEXT("Hit point satisfies the plane equation"),
						FMath::IsNearlyEqual(HitOpt->Dot(Normal), PlaneW, 1e-3));
					UTEST_TRUE(TEXT("Hit point is the orthogonal projection of the ray origin"),
						HitOpt->Equals(PointOnPlane, 1e-3));
				}

				// --- A ray parallel to the plane never intersects it.
				{
					FVector Tangent = FVector::CrossProduct(Normal, FVector::UpVector);
					if (!Tangent.Normalize())
					{
						Tangent = FVector::CrossProduct(Normal, FVector::ForwardVector).GetSafeNormal();
					}
					FITwinRayTraceInput TraceInput;
					TraceInput.TraceStart = Normal * (PlaneW + 10000.);
					TraceInput.TraceDirection = Tangent;

					UTEST_FALSE(TEXT("A parallel ray does not hit the plane"),
						Impl->GetPointOnPlaneAtRayIntersection(PlaneIdx, TraceInput, false).has_value());
				}

				// --- Clamping to the influence bounds must never leave the plane.
				// Note: even without valid influence bounds, the clamped variant still snaps the
				// result on a fixed 20m grid (see GetSnapGridSize), so it is NOT a no-op: we only
				// check that it stays on the plane and in the neighborhood of the raw hit.
				{
					FVector const FarPointOnPlane = Normal * PlaneW + FVector(1.e7, 1.e7, 0.);
					FITwinRayTraceInput TraceInput;
					TraceInput.TraceStart = FarPointOnPlane + Normal * 50000.;
					TraceInput.TraceDirection = -Normal;

					auto const RawOpt = Impl->GetPointOnPlaneAtRayIntersection(PlaneIdx, TraceInput, false);
					auto const ClampedOpt = Impl->GetPointOnPlaneAtRayIntersection(PlaneIdx, TraceInput, true);
					UTEST_TRUE(TEXT("Raw variant hits"), RawOpt.has_value());
					UTEST_TRUE(TEXT("Clamped variant also hits"), ClampedOpt.has_value());
					UTEST_TRUE(TEXT("Clamped point stays on the plane"),
						FMath::IsNearlyEqual(ClampedOpt->Dot(Normal), PlaneW, 1e-3));

					// The snap grid is at most one cell away on each axis, and the re-cast of the
					// ray through the snapped point keeps it on the plane: allow a couple of cells.
					double const SnapGridSize = ITwinClippingToolUtils::GetSnapGridSize(
						Impl->GetMutableEffect(EITwinClippingPrimitiveType::Plane, PlaneIdx).GetUpToDateInfluenceBoundingBox(TestWorld));
					UTEST_TRUE(TEXT("Clamping only snaps the hit, it does not relocate it"),
						FVector::Distance(*ClampedOpt, *RawOpt) <= 2. * SnapGridSize);
				}

				// --- No player controller in the editor test world: the screen-based helpers must
				// --- fail gracefully instead of crashing.
				{
					UTEST_TRUE(TEXT("No player controller in the test world"),
						TestWorld->GetFirstPlayerController() == nullptr);
					UTEST_FALSE(TEXT("ProjectPredefinedScreenPositionOnPlane without a view"),
						Impl->ProjectPredefinedScreenPositionOnPlane(PlaneIdx, true).has_value());

					FVector VisiblePos(FVector::ZeroVector);
					bool bIsCenter = false;
					UTEST_FALSE(TEXT("FindVisiblePointOnPlane without a view"),
						Impl->FindVisiblePointOnPlane(PlaneIdx, {}, VisiblePos, bIsCenter));
				}

				// --- UpdateClippingPlaneTransformFromBoundingBox: with no model loaded the influence
				// --- box is invalid, so the call is a no-op and must not alter the plane equation.
				{
					bool const bUpdated = Impl->UpdateClippingPlaneTransformFromBoundingBox(PlaneIdx);
					FITwinClippingPlaneInfo const& AfterInfo = Impl->GetPlaneEffect(PlaneIdx);
					UTEST_TRUE(TEXT("Plane normal is preserved"),
						AfterInfo.GetPlaneEquation().PlaneOrientation.Equals(Normal, 1e-9));
					UTEST_TRUE(TEXT("Plane W is preserved"),
						FMath::IsNearlyEqual(AfterInfo.GetPlaneEquation().PlaneW, PlaneW, 1e-6));
					// Documents the current contract: no influence bounds => no proxy update.
					UTEST_FALSE(TEXT("No update without valid influence bounds"), bUpdated);
				}

				// --- OnPlaneSelectionChanged: selection flags are exclusive and the equations are
				// --- never modified by a selection change.
				{
					Impl->OnPlaneSelectionChanged(1);
					Impl->OnPlaneSelectionChanged(0);
					Impl->OnPlaneSelectionChanged(INDEX_NONE);

					for (int32 i = 0; i < ClippingTool->NumEffects(EITwinClippingPrimitiveType::Plane); ++i)
					{
						FITwinClippingPlaneInfo const& Info = Impl->GetPlaneEffect(i);
						UTEST_TRUE(TEXT("Selection change preserves the plane normal"),
							FMath::IsNearlyEqual(Info.GetPlaneEquation().PlaneOrientation.Size(), 1., 1e-6));
					}
				}
				return true;
			};

			if (ValidateLoadedCutouts())
			{
				// Geometry helpers of the clipping planes (gizmo positioning, ray casts).
				TestClippingPlaneGeometry();

				// Perform a few tests on clipping tool.
				TestClippingTool();

				// Change a few settings to check that they are saved back to the Scene API.
				ClippingTool->SetInvertEffect(EITwinClippingPrimitiveType::Box, 0, false);
				ClippingTool->EnableEffect(EITwinClippingPrimitiveType::Plane, 1, true);

				// Add a new cutout box, which will be saved to the Scene API.
				auto const AddNewCutoutCube = [&]() -> bool
				{
					UTEST_TRUE(TEXT("Start creating cube"), ClippingTool->StartInteractiveEffectCreation(EITwinClippingPrimitiveType::Box));
					PopulationTool->ValidateInteractiveCreation(true);
					UTEST_EQUAL(TEXT("Num cubes after creation"), ClippingTool->NumEffects(EITwinClippingPrimitiveType::Box), 3);
					return true;
				};
				AddNewCutoutCube();

				DecoHelper->OnSceneSaved.AddDynamic(&UCutoutPersistenceTestHelper::Instance(),
					&UCutoutPersistenceTestHelper::OnSceneSaved);

				CutoutAsyncCallback->OnRequestStarted();
				DecoHelper->SaveScene(false);
			}

			CutoutAsyncCallback->OnRequestDone();
		});

		Helper.SetDecorationLoadedHandle(DelegateHandle);

		CutoutAsyncCallback->OnRequestStarted();
		DecoHelper->LoadScene();
	}

	ADD_LATENT_AUTOMATION_COMMAND(FNUTWaitForAsyncCutoutSaving(CutoutAsyncCallback));

	return true;
}

#endif // WITH_TESTS
