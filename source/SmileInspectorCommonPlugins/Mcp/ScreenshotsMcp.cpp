#ifndef MESHLIB_NO_MCP

#include "McpCaseOperation.h"
#include "McpHelpers.h"

#include "SmileInspectorCommonPlugins/GingivaDeformPlugins.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/PreviewScreenshots.h"

#include "DataModel/StageController.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MRBase64.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MROnInit.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRViewer/MRViewportGlobalBasis.h"

#include <fmt/ranges.h>
#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include <fstream>

namespace
{

constexpr size_t cMaxImagesInAnswer = 4;

struct SceneLook
{
    int activeRevision = -1;
    DataModel::StageID shownStage;
    std::vector<std::pair<std::shared_ptr<MR::Object>, MR::ViewportMask>> visibility;
    std::vector<bool> globalBasisShown;
};

SceneLook sTakeSceneLook()
{
    SceneLook look;
    look.activeRevision = DataModel::Case::instance().getActiveJawPairIndex();
    look.shownStage = DataModel::StageController::instance().getActive();
    for ( const auto& object :
          MR::getAllObjectsInTree<MR::Object>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Any ) )
        look.visibility.emplace_back( object, object->visibilityMask() );
    const auto& viewer = MR::Viewer::instanceRef();
    for ( const auto& viewport : viewer.viewport_list )
        look.globalBasisShown.push_back( viewer.globalBasis && viewer.globalBasis->isVisible( viewport.id ) );
    return look;
}

void sRestoreSceneLook( const SceneLook& look )
{
    if ( DataModel::Case::instance().getActiveJawPairIndex() != look.activeRevision )
        PluginsManager::openSetup( look.activeRevision );
    // the shots put back the stage of the setup they shot, which is not the user's when it was not active
    if ( auto& stageController = DataModel::StageController::instance();
         stageController.getActive() != look.shownStage )
    {
        (void)stageController.switchTo( look.shownStage );
        GingivaDeformPlugins::flushPendingUpdates();
    }
    for ( const auto& [object, mask] : look.visibility )
        object->setVisibilityMask( mask );
    auto& viewer = MR::Viewer::instanceRef();
    for ( size_t i = 0; i < viewer.viewport_list.size() && i < look.globalBasisShown.size(); ++i )
        viewer.viewport_list[i].showGlobalBasis( look.globalBasisShown[i] );
}

MR::Expected<void> sReadStage( const nlohmann::json& args, PreviewScreenshots::CaptureOptions& options )
{
    MR::Expected<void> read;
    const auto requested = args.value( "stage", nlohmann::json() );
    if ( requested == "initial" )
        options.stages = { PreviewScreenshots::Stage::Initial };
    else if ( requested == "final" )
        options.stages = { PreviewScreenshots::Stage::Final };
    else if ( !requested.is_null() )
        read = MR::unexpected( fmt::format( "`stage` is \"initial\" or \"final\"; got {}", requested.dump() ) );
    return read;
}

std::optional<CameraUtils::Projection> sProjectionOf( const nlohmann::json& view )
{
    return view.is_string() ? magic_enum::enum_cast<CameraUtils::Projection>( view.get<std::string>() )
                            : std::optional<CameraUtils::Projection>{};
}

MR::Expected<void> sReadViews( const nlohmann::json& args, PreviewScreenshots::CaptureOptions& options )
{
    MR::Expected<void> read;
    const auto requested = args.value( "views", nlohmann::json() );
    if ( !requested.is_null() && ( !requested.is_array() || requested.empty() ) )
        read = MR::unexpected( fmt::format( "`views` is a non-empty array of view names; got {}", requested.dump() ) );
    else if ( requested.is_array() )
        options.projections.clear();
    for ( const auto& view : requested.is_array() && read ? requested : nlohmann::json::array() )
    {
        const auto projection = sProjectionOf( view );
        if ( projection )
            options.projections.push_back( *projection );
        else if ( read )
            read = MR::unexpected(
                fmt::format(
                    "`views` holds {}: a view is one of {}", view.dump(),
                    fmt::join( magic_enum::enum_names<CameraUtils::Projection>(), ", " ) ) );
    }
    return read;
}

struct ShotsRequest
{
    std::filesystem::path folder; // empty - the images go into the answer
    PreviewScreenshots::CaptureOptions options;
};

MR::Expected<void> sReadFolder( const nlohmann::json& args, ShotsRequest& request )
{
    MR::Expected<void> read;
    const auto folder = args.value( "folder", nlohmann::json() );
    std::error_code ec;
    if ( !folder.is_null() && ( !folder.is_string() || folder.get<std::string>().empty() ) )
        read = MR::unexpected( fmt::format( "`folder` is a non-empty path; got {}", folder.dump() ) );
    // relative to the working folder of the application, which the agent does not know
    else if ( !folder.is_null() )
        request.folder = std::filesystem::absolute( PathUtils::stringToPath( folder.get<std::string>() ), ec );
    if ( read && ec )
        read = MR::unexpected( fmt::format( "`folder` {} cannot be made absolute: {}", folder.dump(), ec.message() ) );
    return read;
}

// without a folder the stage and the views of the settings would make an answer of ten full-size images
void sNarrowToAnswer( const nlohmann::json& args, PreviewScreenshots::CaptureOptions& options )
{
    options.allSetups = false;
    if ( !args.contains( "stage" ) )
        options.stages = { PreviewScreenshots::Stage::Final };
    if ( !args.contains( "views" ) )
        options.projections = { CameraUtils::Projection::Facial };
}

MR::Expected<ShotsRequest> sRequestFromArguments( const nlohmann::json& args )
{
    MR::Expected<ShotsRequest> request = ShotsRequest{ .options = PreviewScreenshots::optionsFromConfig() };
    if ( const auto folder = sReadFolder( args, *request ); !folder )
        request = MR::unexpected( folder.error() );
    if ( request && request->folder.empty() )
        sNarrowToAnswer( args, request->options );
    if ( const auto stage = request ? sReadStage( args, request->options ) : MR::Expected<void>{}; !stage )
        request = MR::unexpected( stage.error() );
    if ( const auto views = request ? sReadViews( args, request->options ) : MR::Expected<void>{}; !views )
        request = MR::unexpected( views.error() );
    if ( request && request->folder.empty() &&
         request->options.stages.size() * request->options.projections.size() > cMaxImagesInAnswer )
        request = MR::unexpected(
            fmt::format(
                "At most {} images come in the answer: give `folder` or fewer `views`.", cMaxImagesInAnswer ) );
    return request;
}

MR::Expected<void> sCheckCanShoot()
{
    MR::Expected<void> canShoot = McpHelpers::checkCaseOpen();
    if ( canShoot && !MR::Viewer::instanceRef().isGLInitialized() )
        canShoot = MR::unexpected(
            std::string(
                "case_screenshots needs the window of SmileInspector, and it runs without one (-noWindow)." ) );
    if ( canShoot )
        // a setup is opened anew for its shots, which resets the dialog of a step
        canShoot = McpHelpers::checkNoStepDialogOpen();
    return canShoot;
}

MR::Expected<nlohmann::json> sImageBlock( const std::filesystem::path& file )
{
    std::ifstream input( file, std::ios::binary );
    const std::string bytes( ( std::istreambuf_iterator<char>( input ) ), std::istreambuf_iterator<char>() );
    const bool jpeg = file.extension() == ".jpg" || file.extension() == ".jpeg";
    MR::Expected<nlohmann::json> block = nlohmann::json::object( {
        { "type", "image" },
        { "data", MR::encode64( reinterpret_cast<const std::uint8_t*>( bytes.data() ), bytes.size() ) },
        { "mimeType", jpeg ? "image/jpeg" : "image/png" },
    } );
    if ( bytes.empty() )
        block = MR::unexpected( fmt::format( "Cannot read the screenshot {}", PathUtils::pathToString( file ) ) );
    return block;
}

MR::Expected<nlohmann::json> sShotsAnswer( const PreviewScreenshots::CaptureResult& shots, const bool imagesInAnswer )
{
    MR::Expected<nlohmann::json> answer;
    auto files = nlohmann::json::array();
    auto images = nlohmann::json::array();
    for ( const auto& file : shots.files )
    {
        files.push_back( PathUtils::pathToString( imagesInAnswer ? file.filename() : file ) );
        const auto image = imagesInAnswer ? sImageBlock( file ) : MR::Expected<nlohmann::json>{};
        if ( !image && answer )
            answer = MR::unexpected( image.error() );
        else if ( imagesInAnswer && image )
            images.push_back( *image );
    }
    auto listed = nlohmann::json::object( { { "files", std::move( files ) }, { "failed", shots.failed } } );
    if ( answer && imagesInAnswer )
        answer = nlohmann::json::object(
            { { "content", std::move( images ) }, { "structuredContent", std::move( listed ) } } );
    else if ( answer )
        answer = std::move( listed );
    return answer;
}

MR::Expected<nlohmann::json> sShoot( const ShotsRequest& request )
{
    std::unique_ptr<MR::UniqueTemporaryFolder> temporaryFolder;
    auto folder = request.folder;
    if ( folder.empty() )
    {
        temporaryFolder = std::make_unique<MR::UniqueTemporaryFolder>();
        folder = *temporaryFolder;
    }
    MR::Expected<nlohmann::json> answer;
    if ( folder.empty() )
        answer =
            MR::unexpected( std::string( "No temporary folder for the screenshots: see the log of SmileInspector." ) );
    const auto look = sTakeSceneLook();
    // the shots take the active setup when they take one
    if ( const int mainRevision = DataModel::Case::instance().getMainJawPairIndex();
         answer && !request.options.allSetups && mainRevision >= 0 && mainRevision != look.activeRevision )
        PluginsManager::openSetup( mainRevision );
    const auto shots = answer ? PreviewScreenshots::capturePreviewLook( folder, request.options )
                              : PreviewScreenshots::CaptureResult{};
    sRestoreSceneLook( look );
    if ( answer && shots.files.empty() )
        answer = MR::unexpected( std::string( "No screenshot was written: see the log of SmileInspector." ) );
    else if ( answer )
        answer = sShotsAnswer( shots, request.folder.empty() );
    return answer;
}

MR::Expected<void> sStartShots( const nlohmann::json& args, const McpCaseOperation::Finish& finish )
{
    const auto request = sRequestFromArguments( args );
    if ( !request )
        return MR::unexpected( request.error() );
    if ( const auto canShoot = sCheckCanShoot(); !canShoot )
        return canShoot;
    finish( sShoot( *request ) );
    return {};
}

nlohmann::json sCaseScreenshots( const nlohmann::json& args )
{
    return McpCaseOperation::run( "case_screenshots", std::bind_front( sStartShots, args ) );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "case_screenshots", "Take the case screenshots",
        "Takes the standard views of the open case as the `screenshots` console scenario does, by the settings of "
        "technical.Plugins.Save.PreviewScreenshots: the main setup made active, crowns and generated gingiva shown, "
        "one image per setup, stage and view. `stage` initial or final and `views` (Facial, Back, Left, Right, Top, "
        "Bottom, ChinUp, Upper, Lower) replace those of the settings. With `folder` the images are written there and "
        "`files` are their paths, every setup the settings ask for; without it only the main setup is shot, by default "
        "the final stage from Facial, at most four images, and they come in the answer, `files` their names. The window is busy while it shoots; afterwards the setup, "
        "the stage, the camera and the visibility are put back. A setup opened for its shots clears the undo history "
        "of SmileInspector, as opening a setup by hand does: so does a shot of several setups, or of the main one while "
        "another is active. Needs the window (not -noWindow); refused while a dialog of a step is open.",
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "folder", MR::Mcp::Schema::String{} )
            .addMemberOpt( "stage", MR::Mcp::Schema::String( { "initial", "final" } ) )
            .addMemberOpt( "views", MR::Mcp::Schema::Array( MR::Mcp::Schema::String{} ) ),
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "files", MR::Mcp::Schema::Array( MR::Mcp::Schema::String{} ) )
            .addMemberOpt( "failed", MR::Mcp::Schema::Number{} )
            .addMemberOpt( "busy", MR::Mcp::Schema::Bool{} )
            .addMemberOpt( "message", MR::Mcp::Schema::String{} ),
        sCaseScreenshots, /*readOnly*/ false );
};

} // namespace

#endif
