#include "BoltonAnalysisPlugin.h"

#include "AtlasButton.h"
#include "GuiViewPortLimitation.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/AppUtils.h"
#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DentalGeometry/ToothLandmarkUtils.h"

#include "DataModel/RoundingPrecision.h"

#include "Geometry/PolylineUtils.h"
#include "Geometry/VectorUtils.h"

#include "Utils/StringUtils.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPointOnObject.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSphereObject.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRPickPointManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

BoltonAnalysisPlugin* sInstance{ nullptr };

BoltonAnalysisPlugin::AnalysisEvaluation sCalculateForTeethset(
    const std::map<ToothID, std::shared_ptr<BoltonAnalysisPlugin::BoltonLandmark>>& landmarks, const float idealRatio,
    const float comparisonTolerance )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    // landmarks in local coordinates of mesh
    const auto occlusalDirUpper = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Upper );
    const auto occlusalDirLower = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Lower );

    BoltonAnalysisPlugin::AnalysisEvaluation evaluation;
    for ( const auto& [toothID, toothLandmark] : landmarks )
    {
        if ( toothID.isUpper() )
            evaluation.upperWidth += toothLandmark->flatWidth( occlusalDirUpper );
        else
            evaluation.lowerWidth += toothLandmark->flatWidth( occlusalDirLower );
    }
    evaluation.ratio = ( evaluation.lowerWidth / evaluation.upperWidth ) * 100.f;

    evaluation.excessTolerated = ( fabs( evaluation.ratio - idealRatio ) <= 100.f * comparisonTolerance );
    if ( !evaluation.excessTolerated )
    {
        if ( evaluation.ratio > idealRatio )
            evaluation.discrepancyConclusion = s_tr( "Mandibular arch too broad." );
        else
            evaluation.discrepancyConclusion = s_tr( "Mandibular arch too narrow." );
    }
    evaluation.estimatedRatio = idealRatio;

    BoltonAnalysisPlugin::AnalysisEvaluation::Excess excess;
    const float estimatedRatio = evaluation.estimatedRatio / 100.f;

    if ( evaluation.ratio < evaluation.estimatedRatio )
    {
        excess.jaw = JawType::Upper;
        excess.value = evaluation.upperWidth - evaluation.lowerWidth / estimatedRatio;
    }
    else
    {
        excess.jaw = JawType::Lower;
        excess.value = evaluation.lowerWidth - evaluation.upperWidth / estimatedRatio;
    }
    evaluation.excess = excess;

    return evaluation;
}

} // namespace

struct BoltonAnalysisDialogStyle : public BaseDialogStyle
{
    // color style
    MR::Color excessColor = MR::Color::white();
    MR::Color fineColor = MR::Color::white();
    MR::Color groupColor = MR::Color::gray();
    MR::Color toothColor = MR::Color::gray();
    MR::Color anteriorLandmarkColor = MR::Color::white();
    MR::Color overallLandmarkColor = MR::Color::white();
    MR::Color textLandmarkColor = MR::Color::white();
    MR::Color textLandmarkOutlineColor = MR::Color::white();
    MR::Color normalTextColor = MR::Color::black();
    MR::Color underlineColor = MR::Color::gray();

    float editSphereRadius = 0.5;
    MR::Color editSphereColor = MR::Color::red();
    MR::Color editSphereActiveColor = MR::Color::red();
    MR::Color editSphereHoveredColor = MR::Color::red();

    // style and sizes
    float dialogWidth() const { return scaleScreenPoint( dialogWidth_ ); };
    float fontSize() const { return fontSize_; /*relative to the application screensize*/ };
    float textBottomOffset() const { return scaleScreenPoint( textBottomOffset_ ); };
    float teethPanelMargin() const { return scaleScreenPoint( teethPanelMargin_ ); }
    float underlineOffset() const { return scaleScreenPoint( underlineOffset_ ); }

    BoltonAnalysisDialogStyle()
    {
        excessColor =
            MR::Color( MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.excessColor">() );
        fineColor =
            MR::Color( MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.fineColor">() );
        groupColor =
            MR::Color( MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.groupColor">() );
        toothColor =
            MR::Color( MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.toothColor">() );
        anteriorLandmarkColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.anteriorLandmarkColor">() );
        overallLandmarkColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.overallLandmarkColor">() );
        textLandmarkColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.textLandmarkColor">() );
        textLandmarkOutlineColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.textLandmarkOutlineColor">() );

        editSphereRadius = MLHelpers::getConfig<float, "technical.BoltonAnalysisPlugin.DialogStyle.editSphereRadius">();
        editSphereColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.editSphereColor">() );
        editSphereHoveredColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.editSphereHoveredColor">() );
        editSphereActiveColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.editSphereActiveColor">() );
        normalTextColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.normalTextColor">() );
        underlineColor =
            MR::Color( MLHelpers::getConfig<MR::Color, "technical.BoltonAnalysisPlugin.DialogStyle.underlineColor">() );

        dialogWidth_ = MLHelpers::getConfig<float, "technical.BoltonAnalysisPlugin.DialogStyle.dialogWidth">();
        fontSize_ = MLHelpers::getConfig<float, "technical.BoltonAnalysisPlugin.DialogStyle.fontSize">();
        textBottomOffset_ =
            MLHelpers::getConfig<float, "technical.BoltonAnalysisPlugin.DialogStyle.textBottomOffset">();
        teethPanelMargin_ =
            MLHelpers::getConfig<float, "technical.BoltonAnalysisPlugin.DialogStyle.teethPanelMargin">();
        underlineOffset_ = MLHelpers::getConfig<float, "technical.BoltonAnalysisPlugin.DialogStyle.underlineOffset">();
    }
protected:
    float fontSize_ = 1.f;
    float textBottomOffset_ = 0.f;
    float teethPanelMargin_ = 0.f;
    float underlineOffset_ = 0.f;
};

struct TeethPanel
{
    TeethPanel( JawType jawType ) { jaw = jawType; }

    bool loadAtlas( const std::filesystem::path& file, const BoltonAnalysisDialogStyle& style )
    {
        // Pressed/Hover/Normal colors
        auto image = ImGuiHelpers::composeSolidImageFromMask( file, style.toothColor );
        if ( !image )
            return false;

        textureAtlasNormal = std::move( image );

        loadFromSettings();

        return true;
    }

    void loadFromSettings()
    {
        std::vector<AtlasButton> cfgButtons =
            MLHelpers::getConfig<std::vector<AtlasButton>, "technical.ToothChartLayout.buttons">();
        for ( auto& cfgButton : cfgButtons )
        {
            auto toothId = ToothID::fromFdi( cfgButton.fdi );
            if ( toothId.jawType() != jaw )
                continue;
            cfgButton.fitToTexture( textureAtlasNormal->getImageWidth(), textureAtlasNormal->getImageHeight() );
            buttons[toothId] = cfgButton;
        }
    }

    bool texturesReady() const { return (bool)textureAtlasNormal; }

    std::shared_ptr<MR::ImGuiImage> textureAtlasNormal;

    std::map<ToothID, AtlasButton> buttons;

    JawType jaw;
};

float BoltonAnalysisPlugin::BoltonLandmark::flatWidth( const MR::Vector3f& occlusal ) const
{
    return VectorUtils::normalComponentOfTo( point1 - point2, occlusal ).length();
}

BoltonAnalysisPlugin::BoltonAnalysisPlugin() : PluginParent( "Bolton Analysis" )
{
    sInstance = this;
}

BoltonAnalysisPlugin::~BoltonAnalysisPlugin() noexcept
{
    sInstance = nullptr;
}

BoltonAnalysisPlugin* BoltonAnalysisPlugin::instance()
{
    return sInstance;
}

std::string BoltonAnalysisPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto checkTeethExist = DataModel::checkBothJawsTeethExist( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();

    return "";
}

void BoltonAnalysisPlugin::createDialogStyle_()
{
    style_ = std::make_unique<BoltonAnalysisDialogStyle>();
}

std::shared_ptr<BoltonAnalysisDialogStyle> BoltonAnalysisPlugin::style()
{
    return std::dynamic_pointer_cast<BoltonAnalysisDialogStyle>( style_ );
}

bool BoltonAnalysisPlugin::onSmilePluginEnable_()
{
    overallIdealRatio_ = MLHelpers::getConfig<float, "clinical.BoltonAnalysis.overallRatio">();
    anteriorsIdealRatio_ = MLHelpers::getConfig<float, "clinical.BoltonAnalysis.anteriorRatio">();
    overallIdealRatioTolerance_ = MLHelpers::getConfig<float, "clinical.BoltonAnalysis.overallTolerance">();
    anteriorsIdealRatioTolerance_ = MLHelpers::getConfig<float, "clinical.BoltonAnalysis.anteriorTolerance">();

    if ( !buttonsUpperPanel_ )
    {
        buttonsUpperPanel_ = std::make_shared<TeethPanel>( JawType::Upper );
        buttonsUpperPanel_->loadAtlas( ImGuiHelpers::getPngFileByNameFromResource( "toothchart/upper.png" ), *style() );
    }
    if ( !buttonsLowerPanel_ )
    {
        buttonsLowerPanel_ = std::make_shared<TeethPanel>( JawType::Lower );
        buttonsLowerPanel_->loadAtlas( ImGuiHelpers::getPngFileByNameFromResource( "toothchart/lower.png" ), *style() );
    }

    // initial
    boltonPoints_ = detectBoltonPoints_();

    std::shared_ptr<DataModel::JawPair> jawPair = DataModel::getActiveJawPair();
    for ( auto& [toothIdIter, boltonPoints] : boltonPoints_ )
    {
        auto toothId = toothIdIter;
        const std::shared_ptr<DataModel::Tooth> tooth = DataModel::getTooth( jawPair, toothId );
        if ( tooth )
        {
            const MR::Mesh& toothMesh = *tooth->meshPtr();

            MR::MeshProjectionResult proj1 = toothMesh.projectPoint( boltonPoints->point1 );
            MR::MeshProjectionResult proj2 = toothMesh.projectPoint( boltonPoints->point2 );

            if ( !proj1 || !proj2 )
                continue;

            MR::PickedPoint pickedPoint1 = proj1.mtp( toothMesh.topology );
            MR::PickedPoint pickedPoint2 = proj2.mtp( toothMesh.topology );

            std::shared_ptr<MR::PickPointManager> pickPointManager = std::make_shared<MR::PickPointManager>();
            pickPointManager->params.surfacePointParams.radiusSizeType =
                MR::SurfacePointWidget::Parameters::PointSizeType::Metrical;
            pickPointManager->params.surfacePointParams.radius = style()->editSphereRadius;
            pickPointManager->params.ordinaryPointColor = style()->editSphereColor;
            pickPointManager->params.lastPointColor = style()->editSphereColor;
            pickPointManager->params.surfacePointParams.activeColor = style()->editSphereActiveColor;
            pickPointManager->params.surfacePointParams.hoveredColor = style()->editSphereHoveredColor;
            pickPointManager->params.canAddPoint = []( std::shared_ptr<MR::VisualObject> /* o*/, int ) -> bool
            {
                return false;
            };

            pickPointManager->params.canRemovePoint = []( std::shared_ptr<MR::VisualObject> /* o*/, int ) -> bool
            {
                return false;
            };

            pickPointManager->params.onPointMove = [this, toothId,
                                                    jawPair]( std::shared_ptr<MR::VisualObject> o, int ) -> bool
            {
                std::shared_ptr<MR::PickPointManager> pickPointManager = pickPointManagers_.at( toothId );
                const auto& surfaceContour = pickPointManager->getSurfaceContour( o );
                assert( surfaceContour.size() == 2 );
                MR::Contour3f points;
                points.emplace_back( surfaceContour.front()->getCoords() );
                points.emplace_back( surfaceContour.back()->getCoords() );

                BoltonLandmark& boltonPoints = *boltonPoints_.at( toothId );

                boltonPoints.point1 = points.front();
                boltonPoints.point2 = points.back();

                // Update bolton analysis calculations
                calculate_();

                return true;
            };

            pickPointManager->appendPoint( tooth, pickedPoint1 );
            pickPointManager->appendPoint( tooth, pickedPoint2 );

            pickPointManagers_.emplace( toothId, pickPointManager );
        }
    }

    calculate_();

    return true;
}

void BoltonAnalysisPlugin::visibilityOnEnable_()
{
    // hide unnecessary 3D objects from scene
    Visibility::setOriginalScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setJawScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setGingivaScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setCrownsTreesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setArchesVisible( false, DataModel::getActiveJawPair() );

    // and show valueable
    Visibility::setTeethTreesVisible( true, DataModel::getActiveJawPair() );
}

void BoltonAnalysisPlugin::connectDataOnEnable_()
{
    // subscribe on events to track teeth pos changes
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::JawPairChanged ||
                 event.type() == Event::Type::StageChanged || event.type() == Event::Type::TeethMeshChanged ||
                 event.type() == Event::Type::TeethCrownChanged || event.type() == Event::Type::TeethStatusChanged )
            {
                // When setting stage this callback is sent for each tooth
                // We should do recalculations once for all.
                needUpdate_ = true;
            }
            else if ( event.type() == Event::Type::AnimationDataChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataAnimation*>( event.data() ) )
                {
                    if ( !eventData->changedTeethIds.empty() )
                        needUpdate_ = true;
                }
            }
        } );
}

void BoltonAnalysisPlugin::viewportOnEnable_()
{
    const auto plugin2horView =
        MR::RibbonSchemaHolder::schema()
            .items[ImGuiHelpers::isCompactMode() ? "Horizontal Viewports" : "Vertical Viewports"]
            .item;
    plugin2horView->action();
}

bool BoltonAnalysisPlugin::onSmilePluginDisable_()
{
    boltonPoints_.clear();
    pickPointManagers_.clear();

    anteriors_.reset();
    overall_.reset();

    return true;
}

void BoltonAnalysisPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void BoltonAnalysisPlugin::preDraw_()
{
    if ( needUpdate_ )
    {
        calculate_();

        needUpdate_ = false;
    }
}

std::optional<BoltonAnalysisPlugin::AnalysisEvaluation> BoltonAnalysisPlugin::anteriorAnalys() const
{
    if ( anteriors_ )
        return *anteriors_;

    return {};
}

std::optional<BoltonAnalysisPlugin::AnalysisEvaluation> BoltonAnalysisPlugin::overallAnalys() const
{
    if ( overall_ )
        return *overall_;

    return {};
}

void BoltonAnalysisPlugin::drawDialogContent_( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    int precision = DataModel::precisionTranslationDefault();

    const std::string idealOverallRatioText = Utils::Strings::roundToString( overallIdealRatio_, "", precision ) +
        std::string( " (+-) " ) + Utils::Strings::roundToString( overallIdealRatioTolerance_, "", precision );

    const std::string idealAnteriorRatioText = Utils::Strings::roundToString(
        anteriorsIdealRatio_, " (+/-) " + Utils::Strings::roundToString( anteriorsIdealRatioTolerance_, "", precision ),
        precision );

    auto generalInfoPrint = [=]( const std::string& message, const std::string& value, const MR::Color& color = {} )
    {
        ImGui::TableNextColumn();
        ImGui::Text( "%s", message.c_str() );
        ImGui::TableNextColumn();
        ImGui::PushStyleColor( ImGuiCol_Text, color.getUInt32() );
        ImGui::Text( "%s", value.c_str() );
        ImGui::PopStyleColor();
    };

    {
        ImGui::PushStyleColor( ImGuiCol_Text, style()->groupColor.getUInt32() );
        MLHELPERS_FINALLY(ImGui::PopStyleColor(););
        auto* font = ImGui::GetFont();
        ImGui::PushFont( NULL, font->LegacySize * 0.9f );
        MLHELPERS_FINALLY(ImGui::PopFont(););
        ImGui::Text( "%s", _tr( "Analysis Result" ) );
    }

    if ( ImGui::BeginTable( "#boltonteethtablegeneralinfo", 2, ImGuiTableFlags_NoSavedSettings ) )
    {
        const float p = ImGui::GetStyle().CellPadding.x;
        const auto size = ImGui::CalcTextSize( idealOverallRatioText.c_str() );
        const float value_width = size.x;
        const float value_height = size.y + menuScaling * 7.f;

        if ( value_width < ImGui::GetContentRegionAvail().x * 0.35f - 2.f * p )
        {
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, ImGui::GetContentRegionAvail().x * 0.65f );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, ImGui::GetContentRegionAvail().x * 0.35f );
        }
        else
        {
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, value_width );
        }

        auto overallExcessColor = ( overall_->excessTolerated ) ? style()->fineColor : style()->excessColor;

        ImGui::TableNextRow( 0, value_height );
        if ( overall_->excess.jaw == JawType::Upper )
        {
            generalInfoPrint(
                s_tr( "Overall Maxillary Excess:" ),
                Utils::Strings::roundToString(
                    fabs( overall_->excess.value ), " mm", DataModel::precisionTranslationDefault() ),
                overallExcessColor );
        }
        else
        {
            generalInfoPrint(
                s_tr( "Overall Mandibular Excess:" ),
                Utils::Strings::roundToString(
                    fabs( overall_->excess.value ), " mm", DataModel::precisionTranslationDefault() ),
                overallExcessColor );
        }
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint(
            s_tr( "Overall Upper Width:" ),
            Utils::Strings::roundToString( overall_->upperWidth, " mm", DataModel::precisionTranslationDefault() ),
            overallExcessColor );
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint(
            s_tr( "Overall Lower Width:" ),
            Utils::Strings::roundToString( overall_->lowerWidth, " mm", DataModel::precisionTranslationDefault() ),
            overallExcessColor );
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint(
            s_tr( "Current Overall Ratio:" ),
            Utils::Strings::roundToString( overall_->ratio, " %", DataModel::precisionTranslationDefault() ),
            overallExcessColor );
        if ( ImGui::IsItemHovered() && !overall_->discrepancyConclusion.empty() )
        {
            ImGui::SetTooltip( "%s", overall_->discrepancyConclusion.c_str() );
        }
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint( s_tr( "Ideal Overall Ratio:" ), idealOverallRatioText );
        ImGui::TableNextRow( 0, value_height );

        auto anteriorExcessColor = ( anteriors_->excessTolerated ) ? style()->fineColor : style()->excessColor;

        ImGui::TableNextRow( 0, value_height );

        if ( anteriors_->excess.jaw == JawType::Upper )
        {
            generalInfoPrint(
                s_tr( "Anterior Maxillary Excess:" ),
                Utils::Strings::roundToString(
                    fabs( anteriors_->excess.value ), " mm", DataModel::precisionTranslationDefault() ),
                anteriorExcessColor );
        }
        else
        {
            generalInfoPrint(
                s_tr( "Anterior Mandibular Excess:" ),
                Utils::Strings::roundToString(
                    fabs( anteriors_->excess.value ), " mm", DataModel::precisionTranslationDefault() ),
                anteriorExcessColor );
        }
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint(
            s_tr( "Anterior Upper Width:" ),
            Utils::Strings::roundToString( anteriors_->upperWidth, " mm", DataModel::precisionTranslationDefault() ),
            anteriorExcessColor );
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint(
            s_tr( "Anterior Lower Width:" ),
            Utils::Strings::roundToString( anteriors_->lowerWidth, " mm", DataModel::precisionTranslationDefault() ),
            anteriorExcessColor );
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint(
            s_tr( "Current Anterior Ratio:" ),
            Utils::Strings::roundToString( anteriors_->ratio, " %", DataModel::precisionTranslationDefault() ),
            anteriorExcessColor );
        if ( ImGui::IsItemHovered() && !anteriors_->discrepancyConclusion.empty() )
        {
            ImGui::SetTooltip( "%s", anteriors_->discrepancyConclusion.c_str() );
        }
        ImGui::TableNextRow( 0, value_height );
        generalInfoPrint( s_tr( "Ideal Anterior Ratio:" ), idealAnteriorRatioText );

        ImGui::EndTable();
    }

    ImGui::Separator();

    {
        ImGui::PushStyleColor( ImGuiCol_Text, style()->groupColor.getUInt32() );
        MLHELPERS_FINALLY(ImGui::PopStyleColor(););
        auto* font = ImGui::GetFont();
        ImGui::PushFont( NULL, font->LegacySize * 0.9f );
        MLHELPERS_FINALLY(ImGui::PopFont(););
        ImGui::Text( "%s", _tr( "Teeth Width" ) );
    }

    const auto stageIdx = AppUtils::getCurrentStage();
    drawTeethRow_(
        JawType::Upper, stageIdx, style_->dialogWidth() - style()->teethPanelMargin(), 0.f, ImGui::GetCursorPos() );
    ImGui::NewLine();
    drawTeethRow_(
        JawType::Lower, stageIdx, style_->dialogWidth() - style()->teethPanelMargin(), 0.f, ImGui::GetCursorPos() );
    ImGui::NewLine();

    {
        auto* font = ImGui::GetFont();
        ImGui::PushFont( font, font->LegacySize * 0.9f );
        MLHELPERS_FINALLY(ImGui::PopFont(););
        ImGui::Text( "%s", _tr( "*The values are shown in mm" ) );
    }
}

void BoltonAnalysisPlugin::postDraw_()
{
    drawLandmarkArrows_(
        style()->anteriorLandmarkColor, style()->overallLandmarkColor, style()->textLandmarkColor,
        style()->textLandmarkOutlineColor );
}

bool BoltonAnalysisPlugin::onMouseDown_( MR::MouseButton /*btn*/, int /*modifiers*/ )
{
    return false;
}

void BoltonAnalysisPlugin::calculate_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto stageIdx = AppUtils::getCurrentStage();

    // Select points presented on stage
    std::map<ToothID, std::shared_ptr<BoltonLandmark>> boltonAnteriorsOnly;
    std::map<ToothID, std::shared_ptr<BoltonLandmark>> boltonAll;
    for ( const auto& [toothId, boltonLandmark] : boltonPoints_ )
    {
        if ( !DataModel::isToothPresented( jawPair, toothId, stageIdx ) )
            continue;

        if ( toothId.isAnterior() )
        {
            boltonAnteriorsOnly.emplace( toothId, boltonLandmark );
        }
        boltonAll.emplace( toothId, boltonLandmark );
    }

    anteriors_ = std::make_shared<AnalysisEvaluation>();
    overall_ = std::make_shared<AnalysisEvaluation>();

    *anteriors_ = sCalculateForTeethset( boltonAnteriorsOnly, anteriorsIdealRatio_, anteriorsIdealRatioTolerance_ );
    *overall_ = sCalculateForTeethset( boltonAll, overallIdealRatio_, overallIdealRatioTolerance_ );
}

std::map<ToothID, std::shared_ptr<BoltonAnalysisPlugin::BoltonLandmark>> BoltonAnalysisPlugin::detectBoltonPoints_()
    const
{
    std::map<ToothID, std::shared_ptr<BoltonLandmark>> boltonPoints;

    const auto& jawPair = DataModel::getActiveJawPair();

    for ( auto toothId : DentalBitset::Presets::boltonOverallTeeth() )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, toothId ) )
        {
            const auto crown = DataModel::getCrown( jawPair, toothId );

            // TODO: calculate similar to the Alveolar Discrepancy plugin
            // EK: now the AD-way seems worse here, since in the AD plugin we project points to plane
            // auto landmark = std::make_shared<BoltonLandmark>();
            // std::tie( landmark->point1, landmark->point2 ) =
            //    ToothLandmarkUtils::calculateMipAndDipLandmarks( tooth, crown );

            MR::Mesh crownMesh;
            if ( tooth->getCrownFaces() && tooth->getCrownFaces()->any() )
            {
                crownMesh.addMeshPart( { *tooth->meshPtr(), &*tooth->getCrownFaces() } );
            }
            else if ( crown && crown->meshPtr() )
            {
                crownMesh = *crown->meshPtr();
            }
            else
            {
                continue; // weird
            }

            const MR::Vector3f& mesial = tooth->getMesialDirection();
            const MR::Vector3f& occlusal = tooth->getOcclusalDirection();
            const MR::Vector3f& buccal = tooth->getBuccalDirection();

            const MR::Vector3f crownCenter = crownMesh.findCenterFromPoints();
            const MR::Plane3f sectionPlane = MR::Plane3f::fromDirAndPt( buccal, crownCenter );
            const MR::PlaneSections sections = MR::extractPlaneSections( crownMesh, sectionPlane );
            if ( sections.empty() )
                continue; // weird

            MR::Polyline3 poly;
            for ( const MR::SurfacePath& section : sections )
                poly.addFromSurfacePath( crownMesh, section );
            if ( PolylineUtils::isEmpty( poly ) )
                continue; // weird

            // EK: the only difference between Bolton and AD algorithms
            const MR::Vector3f mesialSearchDir = ( mesial + occlusal ).normalized();
            const MR::Vector3f distalSearchDir = ( -mesial + occlusal ).normalized();

            const MR::VertId mesialVert = MR::findDirMax( mesialSearchDir, poly );
            const MR::VertId distalVert = MR::findDirMax( distalSearchDir, poly );
            if ( !mesialVert.valid() || !distalVert.valid() )
                continue; // weird

            auto landmark = std::make_shared<BoltonLandmark>();
            landmark->point1 = crownMesh.projectPoint( poly.points[mesialVert] ).proj.point;
            landmark->point2 = crownMesh.projectPoint( poly.points[distalVert] ).proj.point;
            boltonPoints.emplace( toothId, landmark );
        }
    }

    return boltonPoints;
}

void BoltonAnalysisPlugin::drawLandmarkArrows_(
    const MR::Color& anteriorColor, const MR::Color& posteriorColor, const MR::Color& textColor,
    const MR::Color& textOutlineColor )
{
    const auto& jawPair = DataModel::getActiveJawPair();

    auto drawBoltonLandmarkLines =
        [jawPair](
            const MR::Viewport& viewport, const std::map<ToothID, std::shared_ptr<BoltonLandmark>>& landmarks,
            const MR::ImGuiMeasurementIndicators::Params& anteriorParams,
            const MR::ImGuiMeasurementIndicators::Params& posteriorParams, const int stageIdx )
    {
        // landmarks in local coordinates of mesh
        const auto occlusalDirUpper = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Upper );
        const auto occlusalDirLower = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Lower );

        for ( const auto& [toothId, landmark] : landmarks )
        {
            if ( !landmark )
                continue;

            if ( !DataModel::isToothPresented( jawPair, toothId, stageIdx ) )
                continue;

            const std::shared_ptr<DataModel::Tooth> tooth = DataModel::getTooth( jawPair, toothId );
            if ( !tooth )
                continue;

            if ( !tooth->globalVisibility( viewport.id ) )
                continue;

            MR::ImGuiMeasurementIndicators::Text label = fmt::format(
                "{:.1f} mm",
                landmark->flatWidth( toothId.jawType() == JawType::Upper ? occlusalDirUpper : occlusalDirLower ) );

            const MR::ImGuiMeasurementIndicators::Params& params =
                toothId.isAnterior() ? anteriorParams : posteriorParams;

            MR::ImGuiMeasurementIndicators::distance(
                MR::ImGuiMeasurementIndicators::Element::both, params,
                transformToScreenCoords( viewport, tooth->worldXf()( landmark->point1 ) ),
                transformToScreenCoords( viewport, tooth->worldXf()( landmark->point2 ) ), label );
        }
    };

    ImDrawList* const drawList = ImGui::GetBackgroundDrawList();
    MR::ImGuiMeasurementIndicators::Params anteriorParams;
    anteriorParams.list = drawList;
    anteriorParams.colorMain = anteriorColor;
    anteriorParams.colorText = textColor;
    anteriorParams.colorTextOutline = textOutlineColor;

    // basically the same parameters except the color
    MR::ImGuiMeasurementIndicators::Params posteriorParams = anteriorParams;
    posteriorParams.colorMain = posteriorColor;

    const auto stageIdx = AppUtils::getCurrentStage();
    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        HelpersUI::LimitImGuiToViewport limit( viewport, { drawList } );
        drawBoltonLandmarkLines( viewport, boltonPoints_, anteriorParams, posteriorParams, stageIdx );
    }
}

void BoltonAnalysisPlugin::drawTeethRow_(
    const JawType jawType, const int stageIdx, const float chartWidth, const float /*chartHeight*/, const ImVec2& pos )
{
    float posX = pos.x;
    float posY = pos.y;

    auto range = jawType == JawType::Upper ? DentalBitset::Presets::upperTeeth().range()
                                           : DentalBitset::Presets::lowerTeeth().rangeReversed();
    TeethPanel& panel = ( jawType == JawType::Upper ) ? *buttonsUpperPanel_ : *buttonsLowerPanel_;

    // caclulate scaling multipliers
    float totalOriginalWidth = 0.f;

    for ( const auto& toothId : range )
    {
        AtlasButton& button = panel.buttons[toothId];
        totalOriginalWidth += scaleScreenPoint( (float)button.width );
    }
    const float buttonWidthScale = chartWidth / totalOriginalWidth;
    const float buttonHeightScale = buttonWidthScale;

    float fontSize = ImGui::GetFontSize();

    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* imWin = g.CurrentWindow;

    // Calculate layout
    struct ToothButtonInfo
    {
        ImVec2 pos;
        ImVec2 size;
    };
    DentalContainer<ToothButtonInfo> buttonsLayout;
    for ( const auto& toothId : range )
    {
        AtlasButton& button = panel.buttons[toothId];

        auto buttonWidth = buttonWidthScale * scaleScreenPoint( (float)button.width );
        auto buttonHeight = buttonHeightScale * scaleScreenPoint( (float)button.height );

        ImVec2 position = { posX, posY };
        ImVec2 size = { buttonWidth, buttonHeight };
        posX += buttonWidth;

        buttonsLayout[toothId] = { position, size };
    }

    // process ranges
    struct TeethRange
    {
        ToothID start;
        ToothID end;
    };

    const auto& jawPair = DataModel::getActiveJawPair();
    // landmarks in local coordinates of mesh
    const auto occlusalDirUpper = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Upper );
    const auto occlusalDirLower = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Lower );

    // draw
    for ( const auto& toothId : range )
    {
        auto& layout = buttonsLayout[toothId];

        ImGui::SetCursorPos( layout.pos );

        AtlasButton& button = panel.buttons[toothId];

        std::string label = toString( toothId );
        std::string_view labelView = label;

        auto imId = imWin->GetID( labelView.data() );

        const ImRect bb( imWin->DC.CursorPos, addVec( imWin->DC.CursorPos, layout.size ) );
        ImGui::ItemSize( bb );
        ImGui::ItemAdd( bb, imId );

        auto drawList = imWin->DrawList;

        // Render
        if ( panel.texturesReady() )
        {
            auto texture = panel.textureAtlasNormal;

            drawList->AddImage(
                texture->getImTextureId(), bb.Min, bb.Max, button.uv1, button.uv2, MR::Color::white().getUInt32() );
        }
        ImVec2 textSize =
            ImGui::GetFont()->CalcTextSizeA( fontSize * style()->fontSize(), FLT_MAX, 0.f, label.c_str() );

        ImVec2 textPos = bb.Min;
        textPos.x += ( layout.size.x - textSize.x ) / 2;
        textPos.y += toothId.isUpper()
            ? ( layout.size.y - style()->textBottomOffset() * buttonHeightScale - textSize.y )
            : style()->textBottomOffset() * buttonHeightScale;

        auto textColor = style()->normalTextColor;

        drawList->AddText(
            ImGui::GetFont(), fontSize * style()->fontSize(), textPos, textColor.getUInt32(), labelView.data() );

        if ( DataModel::isToothPresented( jawPair, toothId, stageIdx ) &&
             boltonPoints_.find( toothId ) != boltonPoints_.end() )
        {
            textColor = style()->underlineColor;
            float width = boltonPoints_[toothId]->flatWidth(
                toothId.jawType() == JawType::Upper ? occlusalDirUpper : occlusalDirLower );
            std::string labelBottom =
                Utils::Strings::roundToString( width, "", DataModel::precisionTranslationDefault() );

            textSize =
                ImGui::GetFont()->CalcTextSizeA( fontSize * style()->fontSize(), FLT_MAX, 0.f, labelBottom.c_str() );

            textPos = bb.Max;
            textPos.x -= ( layout.size.x + textSize.x ) / 2;
            textPos.y += style()->underlineOffset();

            drawList->AddText(
                ImGui::GetFont(), fontSize * style()->fontSize(), textPos, textColor.getUInt32(), labelBottom.c_str() );
        }
    }
}

MR_REGISTER_RIBBON_ITEM( BoltonAnalysisPlugin )
