#include "MLRestoreSegmentationPlugin.h"

#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DentalGeometry/MLSegmentation/MLPrepareRestoreSegmentation.h"

#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{
void restoreAndShow( const std::filesystem::path& imagePath )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto res = DentalGeometry::MLSegmentation::restoreSegmentationFromImage( jawPair, imagePath ); !res )
    {
        Logs::error( "{}", res.error() );
        return;
    }

    Visibility::hideAll( jawPair );
    Visibility::setJawScansVisible( true, jawPair );
}
} // namespace

void MLRestoreSegmentationPlugin::drawDialog( ImGuiContext* )
{
    if ( ImGuiHelpers::plainButton( "Restore from image" ) )
    {
        MR::FileParameters params;
        params.filters = { { "Images", "*.png;*.bmp;*.jpg;*.jpeg" } };
        MR::openFileDialogAsync( []( const std::filesystem::path& path ) { restoreAndShow( path ); }, params );
    }
}

MLRestoreSegmentationPlugin::MLRestoreSegmentationPlugin() : StateBasePlugin( "ML Restore Segmentation" )
{}

MLRestoreSegmentationPlugin::~MLRestoreSegmentationPlugin() noexcept
{}

std::string MLRestoreSegmentationPlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    if ( const auto checkJawPairsExist = DataModel::checkJawPairsExists(); !checkJawPairsExist )
        return checkJawPairsExist.error();

    const auto& jawPair = DataModel::getActiveJawPair();

    if ( !DataModel::getJawScan( jawPair, JawType::Upper ) && !DataModel::getJawScan( jawPair, JawType::Lower ) )
        return "No jaw scan";

    return std::string();
}

bool MLRestoreSegmentationPlugin::onEnable_()
{
    return true;
}

bool MLRestoreSegmentationPlugin::onDisable_()
{
    return true;
}

MR_REGISTER_RIBBON_ITEM( MLRestoreSegmentationPlugin )
