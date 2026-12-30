#include "PreviewScreenshots.h"

#include "GingivaDeformPlugins.h"
#include "PluginsManager.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/CaseManagement.h"

#include "DataModel/JawPair.h"

#include "MRIOExtras/MRJpeg.h"
#include "MRIOExtras/MRPng.h"
#include "MRMesh/MRImage.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewportCornerController.h"
#include "MRViewer/MRViewportGlobalBasis.h"

namespace PreviewScreenshots
{

namespace
{

// Pixels; larger side than GPU takes gives empty image, and MeshLib does not tell
constexpr int cMaxShotSide = 8192;
// 4K; transparent objects take 192 bytes of GPU memory per pixel, without it they are lost silently
constexpr int cMaxShotPixels = 3840 * 2160;

struct PreviewScreenshotsParams
{
    bool enabled = true;
    bool allSetups = true;
    bool useSetupName = false;
    std::string folderName = "Preview";
    std::vector<CameraUtils::Projection> projections{ CameraUtils::Projection::Facial };
    std::vector<Stage> stages{ Stage::Final };
    ImageFormat format = ImageFormat::Png;
    MR::Vector2i size{ 1920, 1080 };

    MLHELPERS_REFLECTED(
        ( "Enabled", enabled )
        ( "AllSetups", allSetups )
        ( "UseSetupName", useSetupName )
        ( "FolderName", folderName )
        ( "Projections", projections )
        ( "Stages", stages )
        ( "Format", format )
        ( "Size", size ) )
};

const PreviewScreenshotsParams& params()
{
    return MLHelpers::getConfig<PreviewScreenshotsParams, "technical.Plugins.Save.PreviewScreenshots">();
}

const PreviewScreenshotsParams& onSaveParams()
{
    return MLHelpers::getConfig<PreviewScreenshotsParams, "technical.Plugins.Save.PreviewScreenshotsOnSave">();
}

// The close settings win for a save that closes the case; the on-save ones apply to every other save and to a
// close whose own settings are disabled. Null - nothing to capture.
const PreviewScreenshotsParams* paramsForThisSave( const bool beforeClose )
{
    if ( beforeClose && params().enabled )
        return &params();
    if ( onSaveParams().enabled )
        return &onSaveParams();
    return nullptr;
}

// Asked for by caller, not by save: disabled settings do not turn shots off
const PreviewScreenshotsParams& paramsForCapture()
{
    const auto* const prm = paramsForThisSave( true );
    return prm ? *prm : params();
}

std::filesystem::path folderInCase( const PreviewScreenshotsParams& prm )
{
    return PathUtils::stringToPath( prm.folderName );
}

DataModel::StageID stageIdFor( Stage s )
{
    auto& ctrl = DataModel::StageController::instance();
    return s == Stage::Initial ? ctrl.getInitial() : ctrl.getFinal();
}

// Resolves the effective output format. JPEG is unavailable in WASM (MRIOEXTRAS_NO_JPEG
// from CMakeLists.txt) -- requesting it there silently falls back to PNG.
ImageFormat effectiveFormat( ImageFormat requested )
{
#ifdef __EMSCRIPTEN__
    if ( requested == ImageFormat::Jpeg )
    {
        Logs::warn( "PreviewScreenshots: JPEG is not available in WASM builds; using PNG." );
        return ImageFormat::Png;
    }
#endif
    return requested;
}

std::string_view extensionFor( ImageFormat fmt )
{
    return fmt == ImageFormat::Jpeg ? "jpg" : "png";
}

std::filesystem::path makeFilename(
    const std::filesystem::path& screenshotsFolder, std::string_view projectionName, const std::string& caseId,
    const std::string& setupId, std::string_view stageName, ImageFormat fmt )
{
    return screenshotsFolder /
        fmt::format( "{}_{}_{}_{}.{}", projectionName, caseId, setupId, stageName, extensionFor( fmt ) );
}

const std::string& caseIdForFilename( const DataModel::Case& caseInst )
{
    const auto& cloudId = caseInst.getCloudCMSId();
    return cloudId.empty() ? caseInst.getCaseName() : cloudId;
}

std::string setupIdForFilename( const DataModel::JawPair& jp, bool useSetupName )
{
    // Shared with STL naming so both match for the same setup.
    if ( useSetupName )
        return DataModel::setupNameForFilename( jp );
    return jp.getUid();
}

void applyProjectionToAllViewports( CameraUtils::Projection p )
{
    // CameraUtils::setView is parameterized by viewportId; it operates on
    // DataModel::getActiveJawPair() for visibility. We've already switched the active jaw
    // pair in the outer loop, so this picks up the correct one.
    for ( auto& vp : MR::getViewerInstance().viewport_list )
        CameraUtils::setView( vp.id, p );
}

std::vector<CameraUtils::Projection> readProjections( const PreviewScreenshotsParams& prm )
{
    const auto& p = prm.projections;
    if ( p.empty() )
        return { CameraUtils::Projection::Facial }; // fallback so an empty/all-typo list still produces something
    return p;
}

std::vector<Stage> readStages( const PreviewScreenshotsParams& prm )
{
    const auto& s = prm.stages;
    if ( s.empty() )
        return { Stage::Final }; // matches original behavior: screenshot at final position
    return s;
}

CaptureOptions optionsFrom( const PreviewScreenshotsParams& prm )
{
    CaptureOptions opts;
    opts.projections = readProjections( prm );
    opts.stages = readStages( prm );
    opts.allSetups = prm.allSetups;
    opts.useSetupName = prm.useSetupName;
    opts.format = effectiveFormat( prm.format );
    opts.size = prm.size;
    // applyVisibility intentionally left null: inherit the current scene visibility.
    return opts;
}

std::vector<int> indicesToCapture( bool allSetups, int activeIdx, size_t jawPairCount )
{
    if ( !allSetups )
        return { activeIdx };
    std::vector<int> indices;
    indices.reserve( jawPairCount );
    for ( int i = 0; i < static_cast<int>( jawPairCount ); ++i )
        indices.push_back( i );
    return indices;
}

// Returns the folder where files should be written, creating it on disk if a subfolder
// was requested. std::nullopt on failure -- the caller should bail without aborting saveCase.
std::optional<std::filesystem::path> prepareScreenshotsFolder(
    const std::filesystem::path& outputFolder, const PreviewScreenshotsParams& prm )
{
    // FolderName may be empty -> write directly into the case root (no subfolder).
    const auto subFolderName = folderInCase( prm );
    if ( subFolderName.empty() )
        return outputFolder;

    const auto folder = outputFolder / subFolderName;
    std::error_code ec;
    std::filesystem::create_directories( folder, ec );
    if ( ec )
    {
        Logs::warn(
            "PreviewScreenshots: cannot create folder {}: {}", PathUtils::pathToString( folder ),
            MR::systemToUtf8( ec.message() ) );
        return std::nullopt;
    }
    return folder;
}

// Switches the StageController if it isn't already on `stage` (Initial / Final).
void switchToStage( Stage stage )
{
    auto& ctrl = DataModel::StageController::instance();
    const auto stageId = stageIdFor( stage );
    if ( ctrl.getActive() != stageId )
        (void)ctrl.switchTo( stageId );
}

// Writes `img` to disk in the requested format. JPEG is gated behind __EMSCRIPTEN__ because
// MRIOEXTRAS_NO_JPEG is set for WASM in CMakeLists.txt; effectiveFormat() rewrites Jpeg ->
// Png there so the unreachable error path is just compile-time defensive code.
MR::Expected<void> saveImage( const MR::Image& img, const std::filesystem::path& path, ImageFormat fmt )
{
    if ( fmt == ImageFormat::Png )
        return MR::ImageSave::toPng( img, path );
#ifndef __EMSCRIPTEN__
    return MR::ImageSave::toJpeg( img, path );
#else
    // effectiveFormat() rewrites Jpeg -> Png on WASM, so this branch should be unreachable.
    return MR::unexpected( std::string( "JPEG is not available in WASM builds" ) );
#endif
}

MR::Vector2i sShotResolution( const MR::Vector2i& size, const MR::Viewer& viewer )
{
    return {
        size.x > 0 ? size.x : viewer.framebufferSize.x,
        size.y > 0 ? size.y : viewer.framebufferSize.y,
    };
}

// Camera is fitted to viewport: scaled to shot beforehand, it does not crop jaw where proportions of window differ
void sScaleViewports( const MR::Vector2i& resolution, MR::Viewer& viewer )
{
    const auto bounds = viewer.getViewportsBounds();
    const MR::Vector2f scale{
        float( resolution.x ) / MR::width( bounds ), float( resolution.y ) / MR::height( bounds ) };
    for ( auto& vp : viewer.viewport_list )
    {
        const auto& rect = vp.getViewportRect();
        vp.setViewportRect( { MR::mult( rect.min - bounds.min, scale ), MR::mult( rect.max - bounds.min, scale ) } );
    }
}

std::filesystem::path captureOneShot(
    const std::filesystem::path& folder, const std::string& caseId, const std::string& setupId,
    std::string_view stageName, const CameraUtils::Projection projection, const ImageFormat fmt,
    const MR::Vector2i& resolution, MR::Viewer& viewer )
{
    std::vector<MR::ViewportRectangle> windowRects;
    windowRects.reserve( viewer.viewport_list.size() );
    for ( const auto& vp : viewer.viewport_list )
        windowRects.push_back( vp.getViewportRect() );

    sScaleViewports( resolution, viewer );
    applyProjectionToAllViewports( projection );

    const auto path = makeFilename( folder, magic_enum::enum_name( projection ), caseId, setupId, stageName, fmt );
    const MR::Image img = viewer.captureSceneScreenShot( resolution );
    for ( size_t i = 0; i < windowRects.size(); ++i )
        viewer.viewport_list[i].setViewportRect( windowRects[i] );

    if ( const auto saveRes = saveImage( img, path, fmt ); !saveRes )
    {
        Logs::warn( "PreviewScreenshots: failed to save {}: {}", PathUtils::pathToString( path ), saveRes.error() );
        return {};
    }
    return path;
}

// Captures every (stage x projection) shot for a single already-active setup. Walks the
// stage controller and captures one screenshot per configured projection. Appends
// successfully written paths to `result`.
//
// NB: switchToStage fires StageChanged -> AppStatePlugin emits TeethXfChanged ->
// the gingiva deform plugins queue a rebuild, but on the main thread
// the queue is normally flushed only inside preDraw_. captureSceneScreenShot bypasses
// preDrawSignal, so without an explicit drain (GingivaDeformPlugins::flushPendingUpdates) the screenshot
// would carry the previous stage's gingiva.
void captureForSetup(
    const std::shared_ptr<DataModel::JawPair>& jp, const std::filesystem::path& folder, const std::string& caseId,
    const std::vector<Stage>& stages, const std::vector<CameraUtils::Projection>& projections, const ImageFormat fmt,
    const MR::Vector2i& resolution, const bool useSetupName, MR::Viewer& viewer, CaptureResult& result )
{
    const auto setupId = setupIdForFilename( *jp, useSetupName );
    for ( const auto stage : stages )
    {
        switchToStage( stage );
        GingivaDeformPlugins::flushPendingUpdates();

        const auto stageName = magic_enum::enum_name( stage );
        for ( const auto projection : projections )
        {
            const auto path = captureOneShot( folder, caseId, setupId, stageName, projection, fmt, resolution, viewer );
            if ( path.empty() )
                ++result.failed;
            else
                result.files.push_back( path );
        }
    }
}

std::vector<std::filesystem::path> sCapture(
    const std::filesystem::path& outputFolder, const OnProgressStage& onStage, const bool beforeClose )
{
    if ( !DataModel::isCaseOpened() )
        return {};
    const auto* prm = paramsForThisSave( beforeClose );
    if ( !prm )
        return {};

    const auto screenshotsFolder = prepareScreenshotsFolder( outputFolder, *prm );
    if ( !screenshotsFolder )
        return {};

    // taken on the GUI thread, which draws the bar too: it stands meanwhile, the stage tells what goes on
    if ( onStage )
        onStage( { .name = _t( "Preview screenshots" ), .cancelable = false } );

    auto opts = optionsFrom( *prm );
    // Switching setups (openSetup) closes the open tools and clears the history: only a save that closes the case
    // loses nothing by it
    if ( !beforeClose )
        opts.allSetups = false;

    std::vector<std::filesystem::path> result;
    MR::CommandLoop::runCommandFromGUIThread( [&result, &screenshotsFolder, &opts]()
                                              { result = captureOnGuiThread( *screenshotsFolder, opts ).files; } );

    Logs::info( "PreviewScreenshots: wrote {} file(s).", result.size() );
    return result;
}

} // namespace

CaptureOptions optionsFromConfig()
{
    return optionsFrom( paramsForCapture() );
}

std::filesystem::path folderInCaseFromConfig()
{
    return folderInCase( paramsForCapture() );
}

CaptureResult captureOnGuiThread( const std::filesystem::path& outputFolder, const CaptureOptions& opts )
{
    CaptureResult result;

    if ( !DataModel::isCaseOpened() )
        return result;

    auto& caseInst = DataModel::Case::instance();
    const auto& jawPairs = caseInst.getJawPairs();
    if ( jawPairs.empty() )
        return result;

    auto& viewer = MR::getViewerInstance();
    const auto resolution = sShotResolution( opts.size, viewer );
    // window is drawn at its own size already: shot of that size takes no more memory
    const bool asWindow = resolution == viewer.framebufferSize;
    if ( !asWindow &&
         ( std::max( resolution.x, resolution.y ) > cMaxShotSide || resolution.x * resolution.y > cMaxShotPixels ) )
    {
        Logs::error(
            "PreviewScreenshots: Size {} x {} is not shot, a side is at most {}, the area {} pixels.", resolution.x,
            resolution.y, cMaxShotSide, cMaxShotPixels );
        return result;
    }

    std::error_code ec;
    std::filesystem::create_directories( outputFolder, ec );
    if ( ec )
    {
        Logs::warn(
            "PreviewScreenshots: cannot create folder {}: {}", PathUtils::pathToString( outputFolder ),
            MR::systemToUtf8( ec.message() ) );
        return result;
    }

    const int originalActiveIdx = caseInst.getActiveJawPairIndex();
    const auto originalStage = DataModel::StageController::instance().getActive();

    // Snapshot cameras so the caller's view survives the capture loop.
    std::vector<MR::Viewport::Parameters> savedViewportParams;
    savedViewportParams.reserve( viewer.viewport_list.size() );
    for ( const auto& vp : viewer.viewport_list )
        savedViewportParams.push_back( vp.getParameters() );

    auto* const viewCube = opts.hideViewCube ? viewer.basisViewController.get() : nullptr;
    const auto savedViewCubeMask = viewCube ? viewCube->getEnabledMask() : MR::ViewportMask{};
    if ( viewCube )
        viewCube->enable( {} );

    const auto indices = indicesToCapture( opts.allSetups, originalActiveIdx, jawPairs.size() );
    const auto& caseId = caseIdForFilename( caseInst );

    Logs::info(
        "PreviewScreenshots: capturing {} setup(s) x {} stage(s) x {} projection(s) as {} into {}", indices.size(),
        opts.stages.size(), opts.projections.size(), magic_enum::enum_name( opts.format ),
        PathUtils::pathToString( outputFolder ) );

    for ( const int idx : indices )
    {
        // openSetup re-opens even the active setup: it resets every plugin and clears the history
        if ( idx != caseInst.getActiveJawPairIndex() )
            PluginsManager::openSetup( idx );
        const auto& jp = DataModel::getActiveJawPair();
        if ( !jp )
            continue;
        if ( opts.applyVisibility )
            opts.applyVisibility( jp );
        captureForSetup(
            jp, outputFolder, caseId, opts.stages, opts.projections, opts.format, resolution, opts.useSetupName, viewer,
            result );
    }

    // Best-effort restore of the original active setup, its stage and the viewport cameras.
    if ( caseInst.getActiveJawPairIndex() != originalActiveIdx )
        PluginsManager::openSetup( originalActiveIdx );
    if ( auto& ctrl = DataModel::StageController::instance(); ctrl.getActive() != originalStage )
    {
        (void)ctrl.switchTo( originalStage );
        GingivaDeformPlugins::flushPendingUpdates();
    }
    for ( size_t i = 0; i < viewer.viewport_list.size() && i < savedViewportParams.size(); ++i )
        viewer.viewport_list[i].setParameters( savedViewportParams[i] );
    if ( viewCube )
        viewCube->enable( savedViewCubeMask );

    return result;
}

void applyPreviewVisibility( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto mask = MR::ViewportMask::all();
    Visibility::setJawScansVisible( !DataModel::hasTeeth( jawPair ), jawPair, mask );
    Visibility::setGingivaScansVisible( false, jawPair, mask );
    Visibility::setOriginalScansVisible( false, jawPair, mask );
    Visibility::setTeethTreesVisible( true, jawPair, mask );
    Visibility::setGingivasVisible( true, jawPair, mask );
}

CaptureResult capturePreviewLook( const std::filesystem::path& outputFolder, CaptureOptions options )
{
    auto& viewer = MR::Viewer::instanceRef();
    if ( viewer.globalBasis )
        for ( auto& viewport : viewer.viewport_list )
            viewport.showGlobalBasis( false );
    options.applyVisibility = &applyPreviewVisibility;
    return captureOnGuiThread( outputFolder, options );
}

std::vector<std::filesystem::path> captureForSave(
    const std::filesystem::path& outputFolder, const OnProgressStage& onStage, const CaseManagement::Previews previews )
{
    if ( previews == CaseManagement::Previews::None )
        return {};
    return sCapture( outputFolder, onStage, previews == CaseManagement::Previews::BeforeClose );
}

} // namespace PreviewScreenshots
