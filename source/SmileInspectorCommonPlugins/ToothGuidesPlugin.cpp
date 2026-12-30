#include "ToothGuidesPlugin.h"

#include "DeveloperModePlugin.h"
#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "GuiViewPortLimitation.h"
#include "PluginsManager.h"
#include "SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DataModel/ToothStagesUtils.h"

#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRUITestEngine.h"

namespace
{

// The table of the teeth that need the most stages, as tall as it was in Final Position, where it stood
constexpr float cToothGuideTableHeight = 300.f;

ToothGuidesPlugin* sInstance{ nullptr };

} // namespace

ToothGuide ToothGuidesPlugin::makeToothGuide_(
    const std::shared_ptr<DataModel::JawPair>& activeJawPair, const std::shared_ptr<DataModel::Tooth>& tooth )
{
    ToothGuide guide;
    guide.tooth = tooth;

    if ( !activeJawPair )
    {
        guide.stagesMetric = 0.0f;
        Logs::error( "Failed to get stage restrictions, because there is no jaw pair" );
        return guide;
    }

    if ( !activeJawPair->getStageRestrictions().index()[tooth->getToothID()] )
    {
        guide.stagesMetric = 0.0f;
        return guide;
    }

    const DataModel::ClinicalRestriction& restrictions = activeJawPair->getStageRestrictions()[tooth->getToothID()];

    const auto transformsDelta = DataModel::getToothTransformDeltaInitialToFinal( tooth );
    const auto stageNumbers = DataModel::findStageNumberRequirementsForTransforms( transformsDelta, restrictions );

    const auto maxStageNumberTransformIndex =
        std::distance( stageNumbers.begin(), std::max_element( stageNumbers.begin(), stageNumbers.end() ) );
    guide.stagesMetric = stageNumbers[maxStageNumberTransformIndex];

    static const auto printValue = []( const std::string& name, const float val, const float min,
                                       const float max ) -> std::string
    {
        return fmt::format( "{}: {:.2f} / {:.2f}", name, val, val < 0.0f ? min : max );
    };

    guide.textStage = fmt::format( "{} ( {:.2f} )", guide.getStagesCount(), guide.stagesMetric );

    switch ( maxStageNumberTransformIndex )
    {
    case 0:
        guide.textReason = printValue(
            "Inclination", transformsDelta.transforms.inclination.degrees(),
            restrictions.negativeLimits.inclination.degrees(), restrictions.positiveLimits.inclination.degrees() );
        break;
    case 1:
        guide.textReason = printValue(
            "Angulation", transformsDelta.transforms.angulation.degrees(),
            restrictions.negativeLimits.angulation.degrees(), restrictions.positiveLimits.angulation.degrees() );
        break;
    case 2:
        guide.textReason = printValue(
            "Rotation", transformsDelta.transforms.rotation.degrees(), restrictions.negativeLimits.rotation.degrees(),
            restrictions.positiveLimits.rotation.degrees() );
        break;
    case 3:
        guide.textReason = printValue(
            "Mesial", transformsDelta.transforms.mesial.mm(), restrictions.negativeLimits.mesial.mm(),
            restrictions.positiveLimits.mesial.mm() );
        break;
    case 4:
        guide.textReason = printValue(
            "Buccal", transformsDelta.transforms.buccal.mm(), restrictions.negativeLimits.buccal.mm(),
            restrictions.positiveLimits.buccal.mm() );
        break;
    case 5:
        guide.textReason = printValue(
            "Occlusal", transformsDelta.transforms.occlusal.mm(), restrictions.negativeLimits.occlusal.mm(),
            restrictions.positiveLimits.occlusal.mm() );
        break;
    case 6:
        guide.textReason = printValue(
            "Min rotation angle", transformsDelta.minRotationAngle.degrees(), -restrictions.maxAngle.degrees(),
            restrictions.maxAngle.degrees() );
        break;
    default:
        guide.textReason = fmt::format( "Unknown transform index: {}", maxStageNumberTransformIndex );
        break;
    }

    return guide;
}

ToothGuidesPlugin::ToothGuidesPlugin() : PluginParent( "Tooth Guides" )
{
    sInstance = this;
    dataConnectionPersistent_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // Only place pair is asked for: event carries none, and from here on guides keep it themselves.
            // Guides someone already reads are recounted for new pair, others wait to be asked
            if ( event.type() == Event::Type::CaseOpened || event.type() == Event::Type::JawPairChanged )
            {
                resetToothGuides();
                jawPair_ = DataModel::getActiveJawPair();
                if ( requested_ )
                    calculateToothGuides();
            }
            else if ( event.type() == Event::Type::CaseClosed )
            {
                resetToothGuides();
                requested_ = false;
                jawPair_.reset();
            }

            // Follows the chosen jaw whoever reads the guides - Final Position reads them with the colors
            // off. Guides nobody has asked for yet are left to be counted on request.
            if ( event.type() == Event::Type::JawTypeSelected )
            {
                const auto eventData = reinterpret_cast<EventDataJawTypeSelected*>( event.data() );
                setActiveJaw( eventData->jawType );
                if ( requested_ )
                    calculateToothGuides();
            }

            // Teeth moved: guides someone already reads are recounted here, not by whichever plugin
            // happens to show them, so they stay true wherever this tool is on
            if ( event.type() == Event::Type::TeethStagingChanged && requested_ )
            {
                const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() );
                calculateToothGuides( eventData ? eventData->toothIds : DentalBitset{} );
            }
        },
        // Ahead of the readers of the guides, so that they find them counted for the new jaw
        boost::signals2::at_front );
}

ToothGuidesPlugin::~ToothGuidesPlugin()
{
    dataConnectionPersistent_.disconnect();
    sInstance = {};
}

ToothGuidesPlugin* ToothGuidesPlugin::instance()
{
    return sInstance;
}

void ToothGuidesPlugin::calculateToothGuides( const DentalBitset& tids )
{
    requested_ = true;
    const auto teeth = DataModel::getTeeth( jawPair_, activeJawType_ );
    if ( tids.empty() ) // update all guides
    {
        toothGuides_.clear();
        for ( const auto& toothIt : teeth )
        {
            if ( onActiveJaw_( toothIt.id() ) )
                toothGuides_.emplace( makeToothGuide_( jawPair_, *toothIt ) );
        }
        Logs::info( "Tooth guides fully updated; numberOfTeeth: {}", toothGuides_.size() );
    }

    for ( const auto& tid : tids )
    {
        if ( !onActiveJaw_( tid ) )
        {
            continue;
        }

        auto guideIt = std::find_if(
            toothGuides_.begin(), toothGuides_.end(),
            [tid]( const ToothGuide& tg ) { return tg.tooth->getToothID() == tid; } );

        if ( guideIt != toothGuides_.end() )
        {
            toothGuides_.erase( guideIt );
        }

        if ( teeth.index()[tid] )
        {
            toothGuides_.insert( makeToothGuide_( jawPair_, teeth[tid] ) );
            Logs::info( "Tooth guides updated; fdi: {}", tid.fdi() );
        }
        else
        {
            Logs::error( "Failed to find tooth object after its movement; tid: {} ", tid.fdi() );
        }
    }
}

std::multiset<ToothGuide> ToothGuidesPlugin::getToothGuides() const
{
    return toothGuides_;
}

void ToothGuidesPlugin::resetToothGuides()
{
    toothGuides_.clear();
}

void ToothGuidesPlugin::drawDialog( ImGuiContext* ctx )
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        PluginParent::drawDialog( ctx );
}

void ToothGuidesPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( !canShowToothGuides() )
        return;

    ImGui::BeginChild(
        "##ToothGuideSubmenu", { 0.0f, cToothGuideTableHeight }, true,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_HorizontalScrollbar );
    if ( ImGui::BeginTable(
             "##ToothGuideSubmenuTable", 3,
             ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit ) )
    {
        ImGui::TableSetupColumn( _tr( "Tooth" ) );
        ImGui::TableSetupColumn( _tr( "Stages" ) );
        ImGui::TableSetupColumn( _tr( "Reason" ) );
        ImGui::TableHeadersRow();

        auto* compassPlugin = ExperimentalCompassPlugin::instance();
        const auto* pickedTooth = compassPlugin && compassPlugin->isPicked()
            ? static_cast<const void*>( &*compassPlugin->getPickedObject() )
            : nullptr;
        for ( auto it = toothGuides_.rbegin(); it != toothGuides_.rend() && it->isValidStagesMetric(); ++it )
        {
            const auto toothName = toString( it->tooth->getToothID() );
            ImGui::PushID( it->tooth.get() );
            // PushID tells the rows apart for ImGui, but the test engine knows a control by its label, and
            // every row names its own alike
            const MR::UI::TestEngine::TreeGuard rowGroup( toothName );
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );

            // The row is the control: a press takes the compass to that tooth, and a second one lets it go
            const bool selected = pickedTooth == static_cast<const void*>( &*it->tooth );
            if ( ImGuiHelpers::selectable( toothName.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns ) &&
                 compassPlugin )
            {
                if ( !compassPlugin->isEnabled() )
                    PluginsManager::activatePlugin( compassPlugin );

                if ( selected )
                    compassPlugin->reset();
                else
                    compassPlugin->pickObject( it->tooth );
            }
            ImGui::TableSetColumnIndex( 1 );
            ImGui::Text( "%s", it->textStage.c_str() );
            ImGui::TableSetColumnIndex( 2 );
            ImGui::Text( "%s", it->textReason.c_str() );
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void ToothGuidesPlugin::preDraw_()
{
    drawToothGuideTags_();
}

void ToothGuidesPlugin::drawToothGuideTags_()
{
    {
        // auto style = HelpersUI::WithStyle( "GuideToothLabel" );

        ImVec2 spacing = { 6, 6 };

        // determine highest stage
        int stagesMax = 0;
        for ( const ToothGuide& toothGuide : toothGuides_ )
            stagesMax = std::max( stagesMax, toothGuide.getStagesCount() );

        if ( stagesMax == 1 ) // don't show 1's
            return;

        const auto& jawPair = jawPair_;

        // draw labels
        for ( const MR::Viewport& viewport : viewer->viewport_list )
        {
            HelpersUI::LimitImGuiToViewport limit( viewport, { ImGui::GetBackgroundDrawList() } );

            for ( const ToothGuide& toothGuide : toothGuides_ )
            {
                const ToothID tid = toothGuide.tooth->getToothID();
                if ( !Visibility::isJawVisible( jawPair, tid.jawType(), viewport.id ) ||
                     !Visibility::isToothVisible( jawPair, tid, viewport.id ) )
                {
                    continue;
                }

                if ( toothGuide.getStagesCount() == stagesMax )
                {
                    MR::ImGuiMeasurementIndicators::Text text = fmt::format( "{}", stagesMax );
                    // text.defaultFont = ImGui::GetFont(); // Use font from current style
                    text.update();
                    ImVec2 labelSize = text.computedSize;
                    ImVec2 textSize = labelSize;

                    if ( labelSize.x < labelSize.y )
                        labelSize.x = labelSize.y; // make wider too short labels

                    auto worldPos = toothGuide.tooth->worldXf()( toothGuide.tooth->getBoundingBox().center() );
                    ImVec2 labelPos =
                        MR::ImGuiMath::round( ::transformToScreenCoords( viewport, worldPos ) ) - labelSize / 2.f;

                    ImDrawList* list = ImGui::GetBackgroundDrawList();
                    float frameRounding = ImGui::GetStyle().FrameRounding;
                    float frameWidth = ImGui::GetStyle().FrameBorderSize;
                    const ImU32 frameBackground = ImGui::GetColorU32( ImGuiCol_FrameBg );
                    const ImU32 textBackground = ImGui::GetColorU32( ImGuiCol_Text );

                    list->AddRectFilled(
                        labelPos - spacing, labelPos + labelSize + spacing, frameBackground, frameRounding );
                    list->AddRect(
                        labelPos - spacing, labelPos + labelSize + spacing, textBackground, frameRounding, 0,
                        frameWidth );

                    text.draw( *list, labelPos + ImVec2( ( labelSize.x - textSize.x ) / 2, 0.f ), textBackground );

                    // every tooth that needs the most stages, and not the first of them alone
                }
            }
        }
    }
}

void ToothGuidesPlugin::setActiveJaw( const JawType activeJawType )
{
    activeJawType_ = activeJawType;
}

bool ToothGuidesPlugin::onActiveJaw_( const ToothID tid ) const
{
    return activeJawType_ == JawType::Unknown || tid.jawType() == activeJawType_;
}

bool ToothGuidesPlugin::onSmilePluginEnable_()
{
    // The tool answers for its own numbers: Final Position asks for them too, for the colouring of the
    // teeth, but the tags are to show when this one is turned on anywhere
    calculateToothGuides();
    return true;
}

bool ToothGuidesPlugin::onSmilePluginDisable_()
{
    return true;
}

std::string ToothGuidesPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( jawPair_ ); !checkTeethExists )
        return checkTeethExists.error();

    return {};
}

bool ToothGuidesPlugin::canShowToothGuides() const
{
    if ( toothGuides_.empty() )
        return false;

    const bool anyValidStage = std::any_of(
        toothGuides_.begin(), toothGuides_.end(), []( const ToothGuide& tg ) { return tg.isValidStagesMetric(); } );
    if ( !anyValidStage )
        return false;

    return true;
}

MR_REGISTER_RIBBON_ITEM( ToothGuidesPlugin )
