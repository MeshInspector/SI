#include "RenumberPlugin.h"

#include "SaveCasePlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/Gui2D.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/TeethNumerationLabelsPlugin.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/Event.h"

#include "Utils/Logs.h"

#include "MRViewer/ImGuiHelpers.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{
RenumberPlugin* sInstance{ nullptr };
}

RenumberPlugin::RenumberPlugin() : PluginParent( "Renumber" )
{
    sInstance = this;
}

RenumberPlugin::~RenumberPlugin()
{
    sInstance = nullptr;
}

RenumberPlugin* RenumberPlugin::instance()
{
    return sInstance;
}

void RenumberPlugin::resetPending_()
{
    pending_ = {};
    for ( const auto id : DentalBitset::Presets::jawTeeth( JawType::Upper ) )
        pending_[id] = id;
    for ( const auto id : DentalBitset::Presets::jawTeeth( JawType::Lower ) )
        pending_[id] = id;
    showToothMenu_ = false;
}

void RenumberPlugin::updateApplyDisableReason_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    DentalContainer<ToothID> sparseUpper, sparseLower;
    for ( const auto id : DentalBitset::Presets::jawTeeth( JawType::Upper ) )
        if ( pending_[id] != id )
            sparseUpper[id] = pending_[id];
    for ( const auto id : DentalBitset::Presets::jawTeeth( JawType::Lower ) )
        if ( pending_[id] != id )
            sparseLower[id] = pending_[id];

    const bool upperEmpty = sparseUpper.index().empty();
    const bool lowerEmpty = sparseLower.index().empty();

    if ( upperEmpty && lowerEmpty )
    {
        cachedApplyDisableReason_ = s_tr( "Nothing to apply yet." );
        return;
    }
    if ( !upperEmpty )
        if ( const auto r = DataModel::validateRenumbering( jawPair, sparseUpper ); !r )
        {
            cachedApplyDisableReason_ = r.error();
            return;
        }
    if ( !lowerEmpty )
        if ( const auto r = DataModel::validateRenumbering( jawPair, sparseLower ); !r )
        {
            cachedApplyDisableReason_ = r.error();
            return;
        }
    cachedApplyDisableReason_ = {};
}

bool RenumberPlugin::onSmilePluginEnable_()
{
    resetPending_();
    if ( const auto labelsPlugin = TeethNumerationLabelsPlugin::instance() )
    {
        savedLabelsEnabled_ = labelsPlugin->isEnabled();
        labelsPlugin->enable( false );
    }
    updateApplyDisableReason_();
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            const auto t = event.type();
            if ( t == Event::Type::TeethStatusChanged || t == Event::Type::ObjectAdded ||
                 t == Event::Type::ObjectRemoved || t == Event::Type::JawPairChanged || t == Event::Type::CaseClosed )
            {
                resetPending_();
                updateApplyDisableReason_();
            }
        } );
    return true;
}

bool RenumberPlugin::onSmilePluginDisable_()
{
    dataConnection_.disconnect();
    resetPending_();
    if ( savedLabelsEnabled_.has_value() )
    {
        if ( const auto labelsPlugin = TeethNumerationLabelsPlugin::instance() )
            labelsPlugin->enable( *savedLabelsEnabled_ );
        savedLabelsEnabled_.reset();
    }
    return true;
}

std::string RenumberPlugin::disableReason_() const
{
    if ( MR::ProgressBar::isOrdered() )
        return _tr( "Running in progress" );
    if ( const auto check = DataModel::checkCaseOpened(); !check )
        return check.error();
    if ( const auto check = DataModel::checkCaseEditable(); !check )
        return check.error();
    if ( const auto check = DataModel::checkCrownsExists( DataModel::getActiveJawPair() ); !check )
        return check.error();
    if ( const auto check = DataModel::checkRevisionEditable( DataModel::getActiveJawPair() ); !check )
        return check.error();
    return {};
}

void RenumberPlugin::postDraw_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;
    for ( const auto& jaw : DataModel::getActiveJaws() )
    {
        if ( !jaw->isVisible( viewer->viewport().id ) )
            continue;
        for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair, jaw->getJawType() ) )
        {
            const ToothID id = crown->getToothID();
            const auto pos =
                transformToScreenCoords( viewer->viewport(), crown->worldXf()( crown->getBoundingBox().center() ) );
            if ( HelpersUI::Gui2D::drawTextButton( pos, toString( pending_[id] ) ) )
            {
                showToothMenu_ = true;
                selectedTooth_ = id;
            }
        }
    }
}

void RenumberPlugin::drawDialogContent_( ImGuiContext* )
{
    const float buttonWidth = ImGuiHelpers::calcItemWidth( 1 );

    ImGui::TextUnformatted( _tr( "Click a tooth number to change it." ) );

    if ( showToothMenu_ )
    {
        if ( !ImGui::IsPopupOpen( "RenumberToothMenu" ) )
        {
            ImGui::OpenPopup( "RenumberToothMenu" );
            showToothMenu_ = false;
        }
    }
    if ( ImGui::BeginPopup( "RenumberToothMenu" ) )
    {
        MLHELPERS_FINALLY( ImGui::EndPopup(); );
        const ToothID currentPending = pending_[selectedTooth_];
        for ( const auto candidate : DentalBitset::Presets::jawTeeth( selectedTooth_.jawType() ) )
        {
            if ( candidate == currentPending )
                continue;
            const auto label = toString( candidate ) + "##" + std::to_string( candidate.fdi() );
            if ( ImGui::Selectable( label.c_str() ) )
            {
                for ( const auto b : DentalBitset::Presets::jawTeeth( selectedTooth_.jawType() ) )
                {
                    if ( pending_[b] == candidate )
                    {
                        pending_[b] = currentPending;
                        break;
                    }
                }
                pending_[selectedTooth_] = candidate;
                ImGui::CloseCurrentPopup();
                updateApplyDisableReason_();
            }
        }
    }

    const auto jawPair = DataModel::getActiveJawPair();

    const std::string applyLabel = s_tr( "Apply" ) + "##RenumberPlugin";
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, applyLabel.c_str(), { buttonWidth, 0.0f }, nullptr,
             cachedApplyDisableReason_.empty() ? nullptr : cachedApplyDisableReason_.c_str() ) )
    {
        DentalContainer<ToothID> sparseUpper, sparseLower;
        for ( const auto id : DentalBitset::Presets::jawTeeth( JawType::Upper ) )
            if ( pending_[id] != id )
                sparseUpper[id] = pending_[id];
        for ( const auto id : DentalBitset::Presets::jawTeeth( JawType::Lower ) )
            if ( pending_[id] != id )
                sparseLower[id] = pending_[id];

        // The Save of the close dialog, disablePluginsSaveAndCloseCaseWithProgress - here with the teeth renumbered
        // once the plugins are let go, before the save; a failed save is told, and the case stays open
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::YesNo,
              .name = s_tr( "Renumber Teeth" ),
              .texts = { s_tr( "Renumbering will save and close the case. Continue?" ) },
              .okYesCallback = [sparseUpper, sparseLower, jawPair]()
              {
                  if ( MR::Viewer::instanceRef().getPluginInstance<SaveCasePlugin>() )
                  {
                      CaseManagement::disablePluginsSaveAndCloseCaseWithProgress(
                          nullptr,
                          []( const std::string& )
                          {
                              MR::pushNotification(
                                  { .text = s_tr( "Failed to save the case." ), .type = MR::NotificationType::Error } );
                          },
                          // the teeth renumbered once the plugins are let go; a failure saves nothing
                          [sparseUpper, sparseLower, jawPair]()
                          {
                              if ( !sparseUpper.index().empty() )
                              {
                                  if ( const auto r = DataModel::renumberTeeth( jawPair, sparseUpper ); !r )
                                  {
                                      Logs::error( "RenumberPlugin: upper jaw renumber failed: {}", r.error() );
                                      MR::pushNotification(
                                          { .text = s_tr( "Failed to renumber upper jaw." ),
                                            .type = MR::NotificationType::Warning } );
                                      return false;
                                  }
                              }
                              if ( !sparseLower.index().empty() )
                              {
                                  if ( const auto r = DataModel::renumberTeeth( jawPair, sparseLower ); !r )
                                  {
                                      Logs::error( "RenumberPlugin: lower jaw renumber failed: {}", r.error() );
                                      MR::pushNotification(
                                          { .text = s_tr( "Failed to renumber lower jaw." ),
                                            .type = MR::NotificationType::Warning } );
                                      return false;
                                  }
                              }
                              return true;
                          } );
                  }
              } } );
    }

    const std::string cancelLabel = s_tr( "Cancel" ) + "##RenumberPlugin";
    if ( SI::UI::button( SI::UI::ButtonType::Cancel, cancelLabel.c_str(), { buttonWidth, 0.0f } ) )
    {
        enable( false );
    }
}

MR_REGISTER_RIBBON_ITEM( RenumberPlugin )
