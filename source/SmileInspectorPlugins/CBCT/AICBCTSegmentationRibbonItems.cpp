#include "AICBCTSegmentationRibbonItems.h"

#include "../AlignIOScansToCBCTPlugin.h"
#include "AICBCTSegmentationManager.h"

#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRRibbonRegisterItem.h"

CreateAICBCTSegmentationTaskItem::CreateAICBCTSegmentationTaskItem()
  : RibbonMenuItem( "Create AI CBCT Segmentation Task" )
{}

bool CreateAICBCTSegmentationTaskItem::action()
{
    AICBCTSegmentationManager::instance().submitTask();
    return false;
}

std::string CreateAICBCTSegmentationTaskItem::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    return AICBCTSegmentationManager::instance().submitDisableReason();
}

TakeAICBCTSegmentationResultsItem::TakeAICBCTSegmentationResultsItem()
  : RibbonMenuItem( "Get AI CBCT Segmentation Results" )
{}

bool TakeAICBCTSegmentationResultsItem::action()
{
    // alignment stores its CBCT transform to the data model only on disable, so results are taken after it
    if ( const auto alignPlugin = AlignIOScansToCBCTPlugin::instance(); alignPlugin && alignPlugin->isActive() )
    {
        if ( !alignPlugin->enable( false ) )
        {
            Logs::warn( "Get AI CBCT results: {} plugin could not be closed", alignPlugin->name() );
            HelpersUI::ImGuiShowModalDialog(
                { .dialogType = HelpersUI::ModalDialogType::Error,
                  .name = s_tr( "Cannot take AI results" ),
                  .texts = { { s_tr( "Close the IO scans alignment plugin first." ) } } } );
            return false;
        }
    }

    AICBCTSegmentationManager::instance().takeResults();
    return false;
}

std::string TakeAICBCTSegmentationResultsItem::isAvailable(
    const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    return AICBCTSegmentationManager::instance().takeResultsDisableReason();
}

MR_REGISTER_RIBBON_ITEM( CreateAICBCTSegmentationTaskItem )
MR_REGISTER_RIBBON_ITEM( TakeAICBCTSegmentationResultsItem )
