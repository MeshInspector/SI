#include "TeethColorizerPlugin.h"

#include "DeveloperModePlugin.h"
#include "IButtonsWidget.h"
#include "PluginsManager.h"
#include "SIUIElements.h"
#include "TeethMovementTableWidget.h"
#include "ToothGuidesPlugin.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/DentalMeshObjectUtils.h"
#include "DataModelUtils/i18n.h"

#include "Utils/ColorUtils.h"

#include "MRViewer/MRRibbonSchema.h"

namespace
{

TeethColorizerPlugin* sInstance{ nullptr };

#ifdef VIEWER_ONLY
// Under VIEWER_ONLY the "Movement Colors" plugin lives on the Doctor Viewer
// analysis panel as compact popup — only the jaws switcher is shown
struct TeethColorizerViewerDialogStyle : public BaseDialogStyle
{
    TeethColorizerViewerDialogStyle() { noTitleBar_ = true; }

    std::string styleName() const override { return SI::UI::cDialogWindowNoOutlineStyle; }
    float dialogWidth() const override
    {
        return SI::UI::jawChoiceSwitcherPreferredWidth() + 2.f * ImGui::GetStyle().WindowPadding.x;
    }
};
#endif

} // namespace

TeethColorizerPlugin::TeethColorizerPlugin() : SmileBasePlugin( "Movement Colors" )
{
    sInstance = this;
}

TeethColorizerPlugin::~TeethColorizerPlugin()
{
    sInstance = {};
}

TeethColorizerPlugin* TeethColorizerPlugin::instance()
{
    return sInstance;
}

void TeethColorizerPlugin::colorizeTeeth()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const ToothID& tid : DataModel::getTeethIds( jawPair, activeJawType_ ) )
    {
        assert( teethColorMap_.contains( tid ) );
        const MR::Color& toothColor =
            teethColorMap_.contains( tid ) ? teethColorMap_.at( tid ) : predefinedColorsMap_.begin()->second;

        const auto tooth = DataModel::getTooth( jawPair, tid );
        const MR::Mesh& toothMesh = *tooth->meshPtr();

        MR::MeshTexture texture;

        const MR::Color color = toothColor; // Utils::Color::getColorWithChangedAlpha( toothColor, 0.5f );
        texture.pixels = { color };
        texture.resolution = { 1, 1 };

        MR::VertUVCoords uvs;
        const int validVertsCount = toothMesh.topology.lastValidVert() + 1;
        uvs.reserve( validVertsCount );
        for ( int i = 0; i < validVertsCount; ++i )
            uvs.emplace_back( MR::UVCoord{ 0.5f, 0.5f } );

        tooth->setVisualizeProperty( true, MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::all() );
        tooth->setTextures( { std::move( texture ) } );
        tooth->setUVCoords( std::move( uvs ) );

        // EK: it is possible to do almost the same using MR::blend()
        // MR::Color newColor = Utils::Color::getColorWithChangedAlpha( toothColor, 0.5f );
        // newColor = MR::blend( newColor, defaultTeethColor );
        // tooth->setFrontColor( newColor, false );
    }
}

void TeethColorizerPlugin::setActiveJaw( const JawType activeJawType )
{
    activeJawType_ = activeJawType;

    auto toothGuidesPlugin = ToothGuidesPlugin::instance();
    if ( toothGuidesPlugin )
    {
        toothGuidesPlugin->setActiveJaw( activeJawType_ );
        // all of them anew, the old ones dropped
        toothGuidesPlugin->calculateToothGuides( {} );
    }

    recolor_();
}

void TeethColorizerPlugin::recolor_()
{
    resetTeethColoring();
    calculateTeethColorMap();

    if ( isActive() )
    {
        updateOffsetTableColoring();
        colorizeTeeth();
    }
}

void TeethColorizerPlugin::setJawSwitcherNeeded( bool jawSwitcherNeeded )
{
    ownJawSwitcherNeeded_ = jawSwitcherNeeded;
}

bool TeethColorizerPlugin::onSmilePluginEnable_()
{
    initDataFromConfig_();
#ifndef VIEWER_ONLY
    activeJawType_ = ActiveJaw::jaw();
#endif

    auto toothGuidesPlugin = ToothGuidesPlugin::instance();
    if ( toothGuidesPlugin )
    {
        toothGuidesPlugin->setActiveJaw( activeJawType_ );
        // all of them anew, the old ones dropped
        toothGuidesPlugin->calculateToothGuides( {} );
    }

    resetTeethColoring();
    calculateTeethColorMap();
    colorizeTeeth();

    if ( const auto teethMovementTable = TeethMovementTableWidget::instance() )
    {
        teethMovementTable->updateToothColors( teethColorMap_, true );
    }

    return true;
}

bool TeethColorizerPlugin::onSmilePluginDisable_()
{
    resetTeethColoring();

    if ( const auto teethMovementTable = TeethMovementTableWidget::instance() )
    {
        teethMovementTable->updateToothColors( teethColorMap_, false );
    }

    return true;
}

void TeethColorizerPlugin::drawDialog( ImGuiContext* ctx )
{
    if ( !ownJawSwitcherNeeded_ )
        return;
#ifndef VIEWER_ONLY
    // Without its switcher the dialog holds only the coloring options of the developer mode
    if ( !ActiveJaw::switchersInPlugins() && !DeveloperModePlugin::isDeveloperModeEnabled() )
        return;
#endif

    SmileBasePlugin::drawDialog( ctx );
}

void TeethColorizerPlugin::createDialogStyle_()
{
#ifdef VIEWER_ONLY
    style_ = std::make_shared<TeethColorizerViewerDialogStyle>();
#else
    SmileBasePlugin::createDialogStyle_();
#endif
}

void TeethColorizerPlugin::drawDialogContent_( ImGuiContext* )
{
#ifdef VIEWER_ONLY
    drawJawButtons_( 24 );
#else
    if ( ActiveJaw::switchersInPlugins() )
        drawJawButtons_( 28 );

    // This panel with coloring options is planned to be reworked into a full
    // colors manager in the future.
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        ImGui::Text( "%s", _tr( "Coloring options:" ) );
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip(
                "%s",
                _tr( "Predefined colors in config: technical.FinalPosPlugin.ColoringAccordingToGuides.TeethColors" ) );

        const TeethColoringType oldColoringType = coloringType_;
        const auto predefinedId = s_tr( "Predefined colors" ) + "##FinalPosPlugin";
        SI::UI::radioButton(
            predefinedId.c_str(), (int*)&coloringType_, static_cast<int>( TeethColoringType::PredefinedColors ) );
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "%s", _tr( "Use discrete colors from Eva with selected alpha value from slider." ) );

        const auto interpColorsId = s_tr( "Interpolate colors" ) + "##FinalPosPlugin";
        SI::UI::radioButton(
            interpColorsId.c_str(), (int*)&coloringType_, static_cast<int>( TeethColoringType::InterpolateColors ) );
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip(
                "%s",
                _tr(
                    "Interpolate colors from white to the right-most color from Eva with selected alpha value from slider." ) );

        const auto interpAlphaId = s_tr( "Interpolate alpha" ) + "##FinalPosPlugin";
        SI::UI::radioButton(
            interpAlphaId.c_str(), (int*)&coloringType_, static_cast<int>( TeethColoringType::InterpolateAlpha ) );
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip(
                "%s",
                _tr(
                    "Get the right-most color from Eva and interpolate alpha value from 0 to max selected value from slider." ) );

        if ( oldColoringType != coloringType_ )
        {
            calculateTeethColorMap();
            colorizeTeeth();
            updateOffsetTableColoring();
        }

        if ( coloringType_ == TeethColoringType::PredefinedColors )
        {
            // nothing for now
        }
        else if (
            coloringType_ == TeethColoringType::InterpolateColors ||
            coloringType_ == TeethColoringType::InterpolateAlpha )
        {
            ImGui::Text( "%s", _tr( "Final color:" ) );

            bool changed = false;
            if ( SI::UI::slider( "##RedColorFinalPosition", finalRed_, 0, 255, _tr( "Red: %d" ) ) )
                changed = true;

            if ( SI::UI::slider( "##GreenColorFinalPosition", finalGreen_, 0, 255, _tr( "Green: %d" ) ) )
                changed = true;

            if ( SI::UI::slider( "##BlueColorFinalPosition", finalBlue_, 0, 255, _tr( "Blue: %d" ) ) )
                changed = true;

            if ( changed )
            {
                calculateTeethColorMap();
                colorizeTeeth();
                updateOffsetTableColoring();
            }
        }

        ImGui::Text( "%s", _tr( "Max alpha:" ) );
        if ( SI::UI::slider( "##AlphaChannelFinalPosition", alpha_, 0.f, 1.f, _tr( "Alpha: %.1f" ) ) )
        {
            calculateTeethColorMap();
            colorizeTeeth();
            updateOffsetTableColoring();
        }
    }
#endif
}

std::string TeethColorizerPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    if ( DataModel::getActiveJawPair()->getCaseType() == Utils::CaseType::Retainer )
        return "Not available for current case type";

    return {};
}

void TeethColorizerPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethStagingChanged )
            {
                // Guides are recounted by ToothGuidesPlugin itself, ahead of this listener
                calculateTeethColorMap();
                colorizeTeeth();
                updateOffsetTableColoring();
            }

            // Heard only while it is on, as it takes the jaw when enabled. The guides are counted anew by
            // then: they follow the choice themselves, ahead of every other listener.
            if ( event.type() == Event::Type::JawTypeSelected )
            {
                const auto eventData = reinterpret_cast<EventDataJawTypeSelected*>( event.data() );
                activeJawType_ = eventData->jawType;
                recolor_();
            }
        } );
}

void TeethColorizerPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void TeethColorizerPlugin::drawJawButtons_( const float heightUnscaled )
{
    const std::string movementColorsTooltip = s_tr(
        "Each tooth is colored by the volume of its movement from the initial to the final stage. "
        "Movement is measured in stages (not millimeters or angles), so per-tooth values depend on "
        "the clinical constraints of that tooth. Values are normalized to the largest movement "
        "across all teeth on this jaw." );

    ActiveJaw::Choice choice = ActiveJaw::toChoice( activeJawType_ );
    if ( !SI::UI::jawChoiceSwitcher( choice, heightUnscaled, movementColorsTooltip ) )
        return;
#ifdef VIEWER_ONLY
    // The viewer keeps the choice to itself: nothing else there works on a jaw
    setActiveJaw( ActiveJaw::toJawType( choice ) );
#else
    ActiveJaw::set( choice );
#endif
}

void TeethColorizerPlugin::initDataFromConfig_()
{
    alpha_ = MLHelpers::getConfig<float, "technical.FinalPosPlugin.ColoringAccordingToGuides.DefaultAlpha">();

    const auto& colors = MLHelpers::getConfig<
        std::vector<MR::Vector3i>, "technical.FinalPosPlugin.ColoringAccordingToGuides.TeethColors">();
    assert( !colors.empty() );

    if ( !colors.empty() )
    {
        const float denominator = colors.size() > 1 ? static_cast<float>( colors.size() - 1 ) : 1;
        for ( size_t i = 0; i < colors.size(); ++i )
        {
            predefinedColorsMap_.emplace( i / denominator, colors[i] );
        }

        const MR::Color lastColor( *colors.rbegin() );
        finalRed_ = lastColor.r;
        finalGreen_ = lastColor.g;
        finalBlue_ = lastColor.b;
    }
}

void TeethColorizerPlugin::calculateTeethColorMap()
{
    static const MR::Color& initTeethColor = predefinedColorsMap_.begin()->second;

    auto toothGuidesPlugin = ToothGuidesPlugin::instance();
    if ( !toothGuidesPlugin )
    {
        return;
    }

    const auto toothGuides = toothGuidesPlugin->getToothGuides();
    // Each jaw is normalized to its own largest movement, also when both are colored at once
    std::map<JawType, float> maxStagesMetric;
    for ( const ToothGuide& guide : toothGuides )
    {
        float& jawMax = maxStagesMetric[guide.tooth->getToothID().jawType()];
        jawMax = std::max( jawMax, guide.stagesMetric );
    }

    // The chosen jaws only: a tooth left out of the map keeps the default colour in the offset table
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const ToothID& tid : DataModel::getTeethIds( jawPair, activeJawType_ ) )
    {
        auto it = std::find_if(
            toothGuides.begin(), toothGuides.end(),
            [tid]( const ToothGuide& tg ) { return tg.tooth->getToothID() == tid; } );

        const auto jawMaxIt = maxStagesMetric.find( tid.jawType() );
        const float jawMaxStagesMetric = jawMaxIt != maxStagesMetric.end() ? jawMaxIt->second : 0.f;
        if ( it == toothGuides.end() || std::fabs( jawMaxStagesMetric ) < 1.e-6 )
        {
            teethColorMap_[tid] = initTeethColor;
        }
        else
        {
            const float value = it->stagesMetric / jawMaxStagesMetric;

            if ( coloringType_ == TeethColoringType::PredefinedColors )
            {
                for ( const auto& [threshold, color] : predefinedColorsMap_ )
                {
                    if ( value <= threshold )
                    {
                        teethColorMap_[tid] = Utils::Color::getColorWithChangedAlpha( color, alpha_ );
                        break;
                    }
                }
            }
            else if ( coloringType_ == TeethColoringType::InterpolateColors )
            {
                const MR::Color finalColor{ finalRed_, finalGreen_, finalBlue_ };
                const MR::Color color = Utils::Color::getInterpolatedColor( initTeethColor, finalColor, value );
                teethColorMap_[tid] = Utils::Color::getColorWithChangedAlpha( color, alpha_ );
            }
            else // coloringType_ == TeethColoringType::InterpolateAlpha
            {
                const MR::Color finalColor{ finalRed_, finalGreen_, finalBlue_ };
                const float alpha = std::clamp( value * alpha_, 0.f, 1.f );
                teethColorMap_[tid] = Utils::Color::getColorWithChangedAlpha( finalColor, alpha );
            }
        }
    }
}

void TeethColorizerPlugin::updateOffsetTableColoring()
{
    if ( const auto teethMovementTable = TeethMovementTableWidget::instance() )
    {
        teethMovementTable->updateToothColors( teethColorMap_, isActive() );
    }
}

void TeethColorizerPlugin::resetTeethColoring()
{
    teethColorMap_.clear();

    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const ToothID& tid : DataModel::getTeethIds( jawPair ) )
    {
        const auto tooth = DataModel::getTooth( jawPair, tid );
        DentalMeshObjectUtils::resetTextures( tooth );
    }
}

MR_REGISTER_RIBBON_ITEM( TeethColorizerPlugin )
