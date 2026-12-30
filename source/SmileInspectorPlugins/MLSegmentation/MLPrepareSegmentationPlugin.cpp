#include "MLPrepareSegmentationPlugin.h"

#include "SmileInspectorCommonPlugins/OpenCasePlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"

#include "DentalGeometry/MLSegmentation/MLPrepareRestoreSegmentation.h"

#include "Utils/LastFolderHelper.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{
constexpr const char* cLastMLDataProcessingFolderKey = "LastMLDataProcessingFolderKey";
constexpr const char* cLastMLOutputFolderKey = "LastMLOutputFolderKey";

std::vector<std::filesystem::path> collectCaseFiles( const std::filesystem::path& folderPath )
{
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for ( const auto& entry : std::filesystem::directory_iterator( folderPath, ec ) )
    {
        if ( entry.is_directory( ec ) )
        {
            for ( const auto& fileEntry : std::filesystem::directory_iterator( entry.path(), ec ) )
                if ( fileEntry.path().extension() == ".zip" )
                    files.push_back( fileEntry.path() );
        }
        else
        {
            if ( entry.path().extension() == ".zip" )
                files.push_back( entry.path() );
        }
    }
    return files;
}

void startBatch(
    const std::filesystem::path& folder, int resolution, int closeHops,
    const DentalGeometry::MLSegmentation::AugmentationParams& augmentation, const std::filesystem::path& outputFolder )
{
    if ( folder.empty() || !std::filesystem::is_directory( folder ) )
        return;

    LastFolderHelper::setLastFolder( cLastMLDataProcessingFolderKey, folder );

    const std::vector<std::filesystem::path> caseFiles = collectCaseFiles( folder );
    if ( caseFiles.empty() )
    {
        Logs::info( "ML Segmentation: no .zip cases found under {}", PathUtils::pathToString( folder ) );
        return;
    }

    const int count = int( caseFiles.size() );
    MR::ProgressBar::order(
        "ML Segmentation: processing cases",
        [caseFiles, resolution, closeHops, augmentation, outputFolder, count]()
        {
            int failed = 0;
            int crashed = 0;
            for ( int i = 0; i < count; ++i )
            {
                if ( MR::ProgressBar::isCanceled() )
                    break;

                const auto startTime = std::chrono::steady_clock::now();

                const auto& path = caseFiles[i];
                // the batch computes over the case and never shows it, so it is not put into the scene
                const auto resLoad =
                    CaseManagement::loadCaseSync( path, DataModel::CaseFileType::Default, /*openCaseLocally=*/true );
                if ( resLoad )
                {
                    if ( const auto res = DentalGeometry::MLSegmentation::prepareSegmentationImages(
                             DataModel::getActiveJawPair(), resolution, closeHops, augmentation, outputFolder );
                         !res )
                    {
                        Logs::error( "ML Segmentation: {} ({})", res.error(), PathUtils::pathToString( path ) );
                        ++failed;
                    }
                }
                else
                {
                    ++failed;
                    Logs::error( "ML Segmentation: {} ({})", resLoad.error(), PathUtils::pathToString( path ) );
                }
                MR::CommandLoop::runCommandFromGUIThread( []() { DataModel::Case::instance().reset(); } );
                const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - startTime;
                Logs::info(
                    "ML Segmentation: case {} processed in {:.1f} s", PathUtils::pathToString( path.stem() ),
                    elapsed.count() );

                const std::string done = "processed " + std::to_string( i + 1 ) + " / " + std::to_string( count );
                MR::ProgressBar::nextTask( done.c_str() );
            }
            Logs::info(
                "ML Segmentation: batch finished - {} processed, {} failed, {} crashed", count, failed, crashed );
        },
        count );
}

std::string singleCaseUnavailableReason()
{
    if ( const auto res = DataModel::checkCaseOpened(); !res )
        return res.error();
    if ( const auto res = DataModel::checkCaseEditable(); !res )
        return res.error();
    if ( const auto res = DataModel::checkJawPairsExists(); !res )
        return res.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !DataModel::getJawScan( jawPair, JawType::Upper ) && !DataModel::getJawScan( jawPair, JawType::Lower ) )
        return "No jaw scan";
    if ( const auto res = DataModel::checkCrownsExists( jawPair ); !res )
        return res.error();

    return {};
}
} // namespace

void MLPrepareSegmentationPlugin::drawDialog( ImGuiContext* )
{
    static const std::array<int, 3> kResolutions = { 1024, 512, 256 };
    static const std::vector<std::string> kResolutionLabels = { "1024 x 1024", "512 x 512", "256 x 256" };

    SI::UI::combo( "Resolution", &resolutionIndex_, kResolutionLabels );

    ImGui::InputInt( "Fill holes (expand/shrink)", &closeHops_ );
    if ( closeHops_ < 0 )
        closeHops_ = 0;

    ImGui::SeparatorText( "Tilt augmentation" );
    SI::UI::checkbox( "Augment", &augment_ );
    ImGui::BeginDisabled( !augment_ );
    ImGui::InputInt( "Phi count", &phiCount_ );
    if ( phiCount_ < 0 )
        phiCount_ = 0;
    ImGui::InputInt( "Phi step (deg)", &phiStepDeg_ );
    if ( phiStepDeg_ < 0 )
        phiStepDeg_ = 0;
    ImGui::InputInt( "Theta steps", &thetaSteps_ );
    if ( thetaSteps_ < 1 )
        thetaSteps_ = 1;
    ImGui::EndDisabled();

    const DentalGeometry::MLSegmentation::AugmentationParams augmentation = augment_
        ? DentalGeometry::MLSegmentation::AugmentationParams{ phiCount_, phiStepDeg_, thetaSteps_ }
        : DentalGeometry::MLSegmentation::AugmentationParams{ 0, phiStepDeg_, thetaSteps_ };

    ImGui::Separator();

    if ( ImGuiHelpers::plainButton( "Select output folder" ) )
    {
        MR::openFolderDialogAsync(
            [this]( const std::filesystem::path& folder )
            {
                if ( folder.empty() )
                    return;
                outputFolder_ = folder;
                LastFolderHelper::setLastFolder( cLastMLOutputFolderKey, folder );
            },
            outputFolder_ );
    }
    ImGui::TextWrapped(
        "Output: %s", outputFolder_.empty() ? "<not set>" : PathUtils::pathToString( outputFolder_ ).c_str() );

    ImGui::Separator();

    const bool noOutput = outputFolder_.empty();

    auto caseLoaded = singleCaseUnavailableReason();
    ImGui::BeginDisabled( !caseLoaded.empty() || noOutput );
    if ( ImGuiHelpers::plainButton( "Run case" ) )
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        if ( const auto res = DentalGeometry::MLSegmentation::prepareSegmentationImages(
                 jawPair, kResolutions[resolutionIndex_], closeHops_, augmentation, outputFolder_ );
             !res )
            Logs::error( "{}", res.error() );
    }
    ImGui::EndDisabled();
    if ( !caseLoaded.empty() )
    {
        ImGuiHelpers::setDisabledTooltipIfHovered( caseLoaded.c_str() );
    }

    ImGui::BeginDisabled( noOutput );
    if ( ImGuiHelpers::plainButton( "Process all cases" ) )
    {
        const int resolution = kResolutions[resolutionIndex_];
        const int closeHops = closeHops_;
        const auto aug = augmentation;
        const auto outputFolder = outputFolder_;
        MR::openFolderDialogAsync(
            [resolution, closeHops, aug, outputFolder]( const std::filesystem::path& folder )
            { startBatch( folder, resolution, closeHops, aug, outputFolder ); },
            LastFolderHelper::getLastFolder( cLastMLDataProcessingFolderKey ) );
    }

    if ( ImGuiHelpers::plainButton( "Save color legend" ) )
    {
        if ( const auto res = DentalGeometry::MLSegmentation::saveColorLegend( outputFolder_ ); !res )
            Logs::error( "{}", res.error() );
    }
    ImGui::EndDisabled();
}

MLPrepareSegmentationPlugin::MLPrepareSegmentationPlugin() : StateBasePlugin( "ML Prepare Segmentation" )
{}

MLPrepareSegmentationPlugin::~MLPrepareSegmentationPlugin() noexcept
{}

std::string MLPrepareSegmentationPlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    return {};
}

bool MLPrepareSegmentationPlugin::onEnable_()
{
    outputFolder_ = LastFolderHelper::getLastFolder( cLastMLOutputFolderKey );
    return true;
}

bool MLPrepareSegmentationPlugin::onDisable_()
{
    return true;
}

MR_REGISTER_RIBBON_ITEM( MLPrepareSegmentationPlugin )
