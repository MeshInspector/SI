#include "TeethMovementTableWidget.h"

#include "AnimationPlugin.h"
#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "HistoryActions.h"
#include "PluginsManager.h"
#include "RootProtrudeOutBoneWatcherPlugin.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "TeethColorizerPlugin.h"
#include "ToothAxes.h"
#include "ToothStatusLabels.h"
#include "UIUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DataModel/RoundingPrecision.h"
#include "DataModel/XfExtractor.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"

#include "imgui_internal.h" // ImGui::BringWindowToDisplayBack

// the table is drawn onto the draw list, so its style is read rather than pushed
constexpr char cTableStyle[] = "MovementTable";

struct MovementTableStyle
{
    // What the style names, read at every call so that a brand and a change of theme reach the table
    MR::Color backgroundColor() const { return SI::UI::styleColor( cTableStyle, ImGuiCol_FrameBg ); }
    MR::Color titleBarColor() const { return SI::UI::styleColor( cTableStyle, ImGuiCol_TitleBg ); }
    MR::Color titleTextColor() const { return SI::UI::styleColor( cTableStyle, ImGuiCol_Text ); }

    // and the colours of its own: the greys the design has not named, and what the numbers mean
    MR::Color upperJawBackgroundColor = MR::Color::white();
    MR::Color tableTextColor = MR::Color::white();
    MR::Color disableReasonColor = MR::Color::white();
    MR::Color tableNegativeValueColor = MR::Color::white();
    MR::Color interRowLineColor = MR::Color::white();
    MR::Color interColumnLineColor = MR::Color::white();
    MR::Color badTreatmentRestrictionColor = MR::Color::white();
    MR::Color badStageRestrictionColor = MR::Color::white();
    MR::Color guideToothBackgroundColor = MR::Color::white();
    MR::Color ponticColumnColor = MR::Color::white();

    // style and sizes
    float headerHeight = 1.f;
    float rowHeight = 1.f;
    float interRowOffset = 1.f;
    float interQuarterColumnOffset = 1.f;
    float verticalJawsDelimiterWidth = 1.f;
    float verticalLegendDelimiterWidth = 1.f;
    float legendColumnWidth = 1.f;
    float columnMinimumWidth = 1.f;
    float textHorizontalMargin = 1.f;
    float modeControlWidth = 1.f;
    float modeControlOffset = 1.f;
    float modeControlHeight = 1.f;
    bool hideUselessValues = true;

    float headerHeightScaled() const { return scaleScreenPoint( headerHeight ); };
    float rowHeightScaled() const { return scaleScreenPoint( rowHeight ); };
    float interRowOffsetScaled() const { return scaleScreenPoint( interRowOffset ); };
    float interQuarterColumnOffsetScaled() const { return scaleScreenPoint( interQuarterColumnOffset ); };
    float verticalJawsDelimiterWidthScaled() const { return scaleScreenPoint( verticalJawsDelimiterWidth ); };
    float verticalLegendDelimiterWidthScaled() const { return scaleScreenPoint( verticalLegendDelimiterWidth ); };
    float legendColumnWidthScaled() const { return scaleScreenPoint( legendColumnWidth ); };
    float columnMinimumWidthScaled() const { return scaleScreenPoint( columnMinimumWidth ); };
    float textHorizontalMarginScaled() const { return scaleScreenPoint( textHorizontalMargin ); };
    float modeControlWidthScaled() const { return scaleScreenPoint( modeControlWidth ); };
    float modeControlOffsetScaled() const { return scaleScreenPoint( modeControlOffset ); };
    float modeControlHeightScaled() const { return scaleScreenPoint( modeControlHeight ); };

    bool useClassificationGroupsInColoring = false;
    size_t classificationGroupCount = 4;

    // [todo]: remove when we will be able to serialize MR::Color indirect
    void readColors()
    {
        upperJawBackgroundColor =
            MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.upperJawBackgroundColor">();
        tableTextColor = MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.tableTextColor">();
        disableReasonColor = MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.disableReasonColor">();
        tableNegativeValueColor =
            MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.tableNegativeValueColor">();
        interRowLineColor = MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.interRowLineColor">();
        interColumnLineColor = MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.interColumnLineColor">();
        badTreatmentRestrictionColor =
            MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.badTreatmentRestrictionColor">();
        badStageRestrictionColor =
            MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.badStageRestrictionColor">();
        guideToothBackgroundColor =
            MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.guideToothBackgroundColor">();
        ponticColumnColor = MLHelpers::getConfig<MR::Color, "technical.MovementTableStyle.ponticColumnColor">();
    }
    void readSizes()
    {
        headerHeight = MLHelpers::getConfig<float, "technical.MovementTableStyle.headerHeight">();
        rowHeight = MLHelpers::getConfig<float, "technical.MovementTableStyle.rowHeight">();
        interRowOffset = MLHelpers::getConfig<float, "technical.MovementTableStyle.interRowOffset">();
        interQuarterColumnOffset =
            MLHelpers::getConfig<float, "technical.MovementTableStyle.interQuarterColumnOffset">();
        verticalJawsDelimiterWidth =
            MLHelpers::getConfig<float, "technical.MovementTableStyle.verticalJawsDelimiterWidth">();
        verticalLegendDelimiterWidth =
            MLHelpers::getConfig<float, "technical.MovementTableStyle.verticalLegendDelimiterWidth">();
        legendColumnWidth = MLHelpers::getConfig<float, "technical.MovementTableStyle.legendColumnWidth">();
        columnMinimumWidth = MLHelpers::getConfig<float, "technical.MovementTableStyle.columnMinimumWidth">();
        textHorizontalMargin = MLHelpers::getConfig<float, "technical.MovementTableStyle.textHorizontalMargin">();
        modeControlWidth = MLHelpers::getConfig<float, "technical.MovementTableStyle.modeControlWidth">();
        modeControlOffset = MLHelpers::getConfig<float, "technical.MovementTableStyle.modeControlOffset">();
        modeControlHeight = MLHelpers::getConfig<float, "technical.MovementTableStyle.modeControlHeight">();

        useClassificationGroupsInColoring =
            MLHelpers::getConfig<bool, "technical.MovementTable.useClassificationGroupsInColoring">();
        classificationGroupCount = MLHelpers::getConfig<int, "technical.MovementTable.classificationGroupCount">();
        hideUselessValues = MLHelpers::getConfig<bool, "technical.MovementTableStyle.hideUselessValues">();
    }

    // [todo] - use this binding when we will be able to deserialize MR::Color
    MLHELPERS_REFLECTED ( (headerHeight) (rowHeight) (interRowOffset) (interQuarterColumnOffset)
        (verticalJawsDelimiterWidth) (verticalLegendDelimiterWidth) (legendColumnWidth) (columnMinimumWidth)
     (textHorizontalMargin) (modeControlWidth) (modeControlOffset) (modeControlHeight) (tableNegativeValueColor))
};

struct MovementTableMouseWheelIncrements
{
    float fast = FLT_MAX;
    float normal = FLT_MAX;
    float slow = FLT_MAX;

    MLHELPERS_REFLECTED ( (fast) (normal) (slow) )
};

struct MovementTableEnterableValueLimits
{
    float mm = FLT_MAX;
    float degree = FLT_MAX;

    MLHELPERS_REFLECTED ( (mm) (degree) )
};

struct MovementTableEditParameters
{
    MovementTableMouseWheelIncrements incrementsMM;
    MovementTableMouseWheelIncrements incrementsDegree;
    MovementTableEnterableValueLimits maxEnterableValues;

    void readEditParameters()
    {
        incrementsMM =
            MLHelpers::getConfig<MovementTableMouseWheelIncrements, "technical.MovementTable.mouseWheelIncrementsMM">();
        incrementsDegree = MLHelpers::getConfig<
            MovementTableMouseWheelIncrements, "technical.MovementTable.mouseWheelIncrementsDegree">();
        maxEnterableValues =
            MLHelpers::getConfig<MovementTableEnterableValueLimits, "technical.MovementTable.maxEnterableValues">();
    }
};

namespace
{

TeethMovementTableWidget* sInstance{ nullptr };

// The height of the combos of the restrictions panel, which the button beside them keeps to
constexpr float cRestrictionsRowHeightUnscaled = 24.f;

bool sIsTableEditable()
{
    return AppState::getWorkflowMode() == AppState::WorkflowMode::FinalPosition ||
        AppState::getWorkflowMode() == AppState::WorkflowMode::Staging;
}

MR::Expected<void> sCheckTableEditable()
{
    if ( !sIsTableEditable() )
        return MR::unexpected( s_tr( "Offset values only can be edited in final position or staging" ) );
    return {};
}

struct CanvasContext
{
    ImDrawList* canvas = nullptr;
    ImVec2 startPos;
    ImVec2 finPos;
    float tableBottomLine = 0.f;
};

enum RowIdentities : size_t
{
    LegendRow,
    OcclusalTranslationRow,
    MesialTranslationRow,
    BuccalTranslationRow,
    OwnRotationRow,
    InclinationRotationRow,
    AngulationRotationRow
};

RowIdentities clinicalMotionToUI( const TeethTransforms::ElementaryMovementType movement )
{
    switch ( movement )
    {
    case TeethTransforms::ElementaryMovementType::AngulationRotation:
        return RowIdentities::AngulationRotationRow;
    case TeethTransforms::ElementaryMovementType::BuccalTranslation:
        return RowIdentities::BuccalTranslationRow;
    case TeethTransforms::ElementaryMovementType::InclinationRotation:
        return RowIdentities::InclinationRotationRow;
    case TeethTransforms::ElementaryMovementType::MesialTranslation:
        return RowIdentities::MesialTranslationRow;
    case TeethTransforms::ElementaryMovementType::OcclusalTranslation:
        return RowIdentities::OcclusalTranslationRow;
    case TeethTransforms::ElementaryMovementType::OwnRotation:
        return RowIdentities::OwnRotationRow;
    default:
        break;
    }
    return RowIdentities::LegendRow;
}

std::vector<RowIdentities> clinicalMotionsToUI( const std::vector<TeethTransforms::ElementaryMovementType>& movements )
{
    std::vector<RowIdentities> result;
    result.reserve( movements.size() );
    for ( const auto& movement : movements )
        result.push_back( clinicalMotionToUI( movement ) );
    return result;
}

float extractElementaryValue( RowIdentities movement, const XfUtils::TransformValuesNamed& limit )
{
    switch ( movement )
    {
    case RowIdentities::OcclusalTranslationRow:
        return limit.occlusal.mm();
        break;
    case RowIdentities::MesialTranslationRow:
        return limit.mesial.mm();
        break;
    case RowIdentities::BuccalTranslationRow:
        return limit.buccal.mm();
        break;
    case RowIdentities::OwnRotationRow:
        return limit.rotation.degrees();
        break;
    case RowIdentities::InclinationRotationRow:
        return limit.inclination.degrees();
        break;
    case RowIdentities::AngulationRotationRow:
        return limit.angulation.degrees();
        break;

    default:
        return 0.f;
    };
}

std::string getMovementTypeName( size_t row )
{
    switch ( row )
    {
    case RowIdentities::OcclusalTranslationRow:
        return "occlusal";
    case RowIdentities::MesialTranslationRow:
        return "mesial";
    case RowIdentities::BuccalTranslationRow:
        return "buccal";
    case RowIdentities::OwnRotationRow:
        return "rotation";
    case RowIdentities::InclinationRotationRow:
        return "inclination";
    case RowIdentities::AngulationRotationRow:
        return "angulation";
    default:
        return "unknown";
    }
}

// Teeth are the columns of the table: one added or removed, alone or in the tree that came or went, changes them
bool sAddsOrRemovesTooth( const Event& event )
{
    MR::Object* changedObject = nullptr;
    if ( event.type() == Event::Type::ObjectAdded )
    {
        if ( const auto eventData = static_cast<const EventDataObjectAdded*>( event.data() ) )
            changedObject = eventData->object.get();
    }
    else if ( event.type() == Event::Type::ObjectRemoved )
    {
        if ( const auto eventData = static_cast<const EventDataObjectRemoved*>( event.data() ) )
            changedObject = eventData->object.get();
    }
    if ( !changedObject )
        return false;
    return dynamic_cast<const DataModel::Tooth*>( changedObject ) ||
        MR::getDepthFirstObject<DataModel::Tooth>( changedObject, MR::ObjectSelectivityType::Any );
}

} // namespace

struct ToothTransformData
{
    ToothID toothId;
    XfUtils::TransformValues extractedTransforms; // dependent from ToothTransformDeltaMode
    XfUtils::TransformValues fullTreatmentTransforms; // from initial to final
    std::vector<RowIdentities> treatmentRestrictionsFailed;
    std::vector<RowIdentities> stageRestrictionsFailed;
    DataModel::ClinicalRestriction treatmentRestrictions;
    DataModel::ClinicalRestriction stageRestrictions;
    int classifiedGroup = -1; // group classified based on movement amount
    std::function<void( const XfUtils::TransformValues& )> setter;
};

struct TableDataProvider
{
public:
    virtual ToothTransformData* toothData( const size_t index ) = 0;
    virtual MovementTableStyle* style() = 0;
};

struct TeethTransformCache final
{
    TeethTransformCache() {}

    // clinicalAxes: dental axes of tooth from its centre, as clinical limits count, in place of compass axes
    void rebuildCache( const TeethTransforms::ToothTransformDeltaMode mode, const bool clinicalAxes )
    {
        // asked anew by every call: settings change compass axes while table is open
        const auto tableAxes = [clinicalAxes]()
        {
            return clinicalAxes ? TeethTransforms::ToothMovementAxes{} : ToothAxes::get();
        };
        const auto& jawPair = DataModel::getActiveJawPair();
        quadrantIndices.clear();
        teethData.clear();
        cacheMode = mode;
        const bool showPontics = MLHelpers::getConfig<bool, "technical.MovementTable.showPontics">();
        for ( auto quadrant :
              { JawQuadrant::UpperRight, JawQuadrant::UpperLeft, JawQuadrant::LowerRight, JawQuadrant::LowerLeft } )
        {
            const size_t probableIndex = teethData.size();
            size_t itemsAdded = 0;
            std::vector<ToothID> sortedTeeth;
            const auto quadrantTeeth = DataModel::getQuadrantTeeth( jawPair, quadrant, DataModel::ExactToothType::Any );
            for ( const auto& tooth : quadrantTeeth )
                sortedTeeth.push_back( tooth.id() );
            if ( quadrant == JawQuadrant::LowerRight || quadrant == JawQuadrant::LowerLeft )
                std::reverse( sortedTeeth.begin(), sortedTeeth.end() );

            for ( const auto& toothID : sortedTeeth )
            {
                if ( !showPontics && toothID.isPontic() )
                    continue;

                ToothTransformData data;
                data.toothId = toothID;
                data.extractedTransforms =
                    TeethTransforms::getToothDeltaTransform( jawPair, toothID, mode, tableAxes() );
                data.fullTreatmentTransforms = TeethTransforms::getToothDeltaTransform(
                    jawPair, toothID, TeethTransforms::ToothTransformDeltaMode::InitialToFinal );
                const auto cachedTooth = DataModel::getTooth( jawPair, toothID );
                if ( !( cachedTooth && cachedTooth->allowsScalingXf() ) )
                {
                    data.treatmentRestrictions = jawPair->getTreatmentRestrictions()[toothID];
                    data.stageRestrictions = jawPair->getStageRestrictions()[toothID];
                    const auto treatmentCheckResult = TeethTransforms::checkTreatmentRestrictions(
                        TeethTransforms::getToothDeltaTransform(
                            jawPair, toothID, TeethTransforms::ToothTransformDeltaMode::InitialToFinal ),
                        data.treatmentRestrictions );
                    const auto stageCheckResult = TeethTransforms::checkTreatmentRestrictions(
                        TeethTransforms::getToothDeltaTransform(
                            jawPair, toothID, TeethTransforms::ToothTransformDeltaMode::PreviousToActive ),
                        data.stageRestrictions );

                    data.treatmentRestrictionsFailed = clinicalMotionsToUI( treatmentCheckResult );
                    data.stageRestrictionsFailed = clinicalMotionsToUI( stageCheckResult );
                }

                data.setter = [jawPair, mode, toothID, tableAxes]( const XfUtils::TransformValues& values )
                {
                    const auto tooth = DataModel::getTooth( jawPair, toothID );
                    if ( !tooth )
                        return;

                    const auto activeStageIndex = DataModel::getActiveStageIndex();
                    const auto toothFinalStageIndex = tooth->getStages().getFinalStageIndex();

                    auto newXf = TeethTransforms::addToothDeltaTransform( jawPair, toothID, mode, values, tableAxes() );
                    DentalBitset changedIds;
                    changedIds.insert( toothID );

                    bool previousStageChangeNeeded = false;
                    const int previousStage = activeStageIndex - 1;
                    if ( mode == TeethTransforms::ToothTransformDeltaMode::PreviousToActive )
                    {
                        if ( previousStage > 0 )
                        {
                            previousStageChangeNeeded =
                                mode == TeethTransforms::ToothTransformDeltaMode::PreviousToActive &&
                                !tooth->getStages().hasKeyPoint( previousStage );
                        }
                    }

                    if ( mode == TeethTransforms::ToothTransformDeltaMode::InitialToFinal ||
                         ( activeStageIndex == toothFinalStageIndex && !previousStageChangeNeeded ) )
                    {
                        MR::AppendHistory<SI::HistoryActions::TeethFinalXfChanged>( changedIds );
                        tooth->getStages().setFinalXf( newXf );
                    }
                    else
                    {
                        // we do not support overcorrection transforms now
                        if ( activeStageIndex > toothFinalStageIndex )
                        {
                            Logs::error(
                                "Offset table: try change tooth transform on active stage index {} after tooth final stage index {}",
                                activeStageIndex, toothFinalStageIndex );
                            return;
                        }

                        MR::AppendHistory<SI::HistoryActions::TeethStagesChanged>( changedIds );

                        // In PreviousToActive mode we add keypoint to previous stage if it has none
                        if ( previousStageChangeNeeded )
                        {
                            const MR::AffineXf3f previousStageXf =
                                DataModel::calcToothStageTransform( jawPair, toothID, previousStage );
                            DataModel::addToothStage(
                                tooth, previousStage, previousStageXf, DataModel::StagingKeyPointType::Manual,
                                DataModel::MovementFilter{}, DataModel::ToothMotionType::All,
                                DataModel::StagingKeyPointOrigin::Doctor );
                        }

                        if ( activeStageIndex == toothFinalStageIndex )
                            tooth->getStages().setFinalXf( newXf );
                        else if ( tooth->getStages().hasKeyPoint( activeStageIndex ) )
                        {
                            DataModel::setToothStageTransform( jawPair, toothID, activeStageIndex, newXf );
                        }
                        else
                        {
                            DataModel::addToothStage(
                                tooth, activeStageIndex, newXf, DataModel::StagingKeyPointType::Manual,
                                DataModel::MovementFilter{}, DataModel::ToothMotionType::All,
                                DataModel::StagingKeyPointOrigin::Doctor );
                        }
                    }
                    EventDataTeethChanged eventData;
                    eventData.toothIds = changedIds;
                    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
                };

                teethData.push_back( data );

                itemsAdded++;
            }
            if ( itemsAdded > 0 )
                quadrantIndices.push_back( { probableIndex, quadrant } );
        }
    }

    void classifyGroup( const size_t groupsCount )
    {
        if ( teethData.empty() || groupsCount == 0 )
            return;

        // parameters
        const float minimumThreshold = MLHelpers::getConfig<float, "technical.MovementTable.minimumThreshold">();
        // calculate amount for each tooth and find a tooth guide
        float maxMovement = 0.f;

        std::map<ToothID, float> calculatedMovementsMap;
        for ( const auto& tooth : teethData )
        {
            const float movementAmount = std::abs( tooth.fullTreatmentTransforms.mesial.mm() ) +
                std::abs( tooth.fullTreatmentTransforms.occlusal.mm() ) +
                std::abs( tooth.fullTreatmentTransforms.buccal.mm() );

            calculatedMovementsMap.insert( { tooth.toothId, movementAmount } );

            if ( movementAmount > maxMovement )
                maxMovement = movementAmount;
        }

        // set group for teeth
        const float linearStep = std::clamp( maxMovement - minimumThreshold, 0.f, maxMovement ) / groupsCount;

        if ( linearStep >= DataModel::precisionTranslationDefault() )
        {
            for ( auto& tooth : teethData )
            {
                float movementAmount = calculatedMovementsMap[tooth.toothId];
                tooth.classifiedGroup =
                    int( std::clamp( movementAmount - minimumThreshold, 0.f, maxMovement ) / linearStep );
            }
        }
    }

    TeethTransforms::ToothTransformDeltaMode cacheMode = TeethTransforms::InitialToFinal;
    std::vector<ToothTransformData> teethData;
    std::vector<std::pair<size_t, JawQuadrant>> quadrantIndices;
    size_t classificationGroupCount = 0;
};

struct TeethTransformViewModel
{
    TeethTransformViewModel()
    {
        // style_ = MLHelpers::getConfig<MovementTableStyle, "technical.MovementTableStyle">();
        style_.readSizes();
        style_.readColors();
        editParams_.readEditParameters();
    }

    MovementTableStyle style_;
    MovementTableEditParameters editParams_;

    MovementTableStyle& style() { return style_; }
    MovementTableEditParameters& editParams() { return editParams_; }

    ToothTransformData* toothData( const ToothID& tid ) const
    {
        for ( auto& toothData : data->teethData )
        {
            if ( toothData.toothId == tid )
                return &toothData;
        }
        return nullptr;
    }

    struct ColumnModel
    {
        virtual float width() const { return 0.f; }
        virtual void draw( const CanvasContext&, std::function<std::optional<std::string>()> = nullptr ) {};
        void setPosition( float pos ) { position_ = pos; }
        virtual void setDataProvider( TeethTransformViewModel* provider ) { this->dataProvider_ = provider; }
        MovementTableStyle* style() const { return &dataProvider_->style(); }
        float cellHeight( const size_t row ) const
        {
            return row == 0 ? style()->headerHeightScaled() : style()->rowHeightScaled();
        }
        ImVec2 cellPos( const size_t row ) const
        {
            float verticalPosition =
                ( row == 0 ) ? 0 : style()->headerHeightScaled() + ( row - 1 ) * style()->rowHeightScaled();
            if ( row >= 4 )
                verticalPosition += style()->interRowOffsetScaled();

            return { position(), verticalPosition };
        }
        ImVec2 cellRect( const size_t row ) const { return { width(), cellHeight( row ) }; }

        float position() const { return position_; }
        void doHover( const int row ) { hoveredRow_ = row; }
        bool isHovered( const size_t row ) const
        {
            if ( hoveredRow_ == (int)row )
                return true;
            return false;
        }

        float position_ = 0.f;
        TeethTransformViewModel* dataProvider_ = nullptr;
        int hoveredRow_ = 0;
    };

    struct LegendColumn : public ColumnModel
    {
        float width() const override { return style()->legendColumnWidthScaled(); }

        void draw( const CanvasContext& context, std::function<std::optional<std::string>()> = nullptr ) override
        {
#ifndef VIEWER_ONLY
            drawCell( context, 0, s_tr( "Tooth" ) );
#endif
            drawCell( context, 1, s_tr( "Occl. (mm)" ) );
            drawCell( context, 2, s_tr( "Mes. (mm)" ) );
            drawCell( context, 3, s_tr( "Bucc. (mm)" ) );
            drawCell( context, 4, s_tr( "Rot. (*)" ) );
            drawCell( context, 5, s_tr( "Incl. (*)" ) );
            drawCell( context, 6, s_tr( "Ang. (*)" ) );
        };

        void drawCell( const CanvasContext& context, const size_t row, const std::string& label )
        {
            // redraw background for hover
            if ( row > 0 && isHovered( row ) )
            {
                const ImVec2 bkStart = addVec( cellPos( row ), context.startPos );
                const ImVec2 bkEnd = addVec( bkStart, cellRect( row ) );
                context.canvas->AddRectFilled( bkStart, bkEnd, MR::Color::yellow().getUInt32() );
            }

            const float fontSize = ImGui::GetFontSize();

            const float legendFontAdjustement = 1.f;

            const ImVec2 textSize =
                ImGui::GetFont()->CalcTextSizeA( fontSize + legendFontAdjustement, FLT_MAX, 0.f, label.c_str() );

            const MR::Color color = ( row == 0 ) ? style()->titleTextColor() : style()->tableTextColor;

            // legend column aligned by left
            ImVec2 textPos = cellPos( row );

            textPos =
                addVec( textPos, { style()->textHorizontalMarginScaled(), ( cellRect( row ).y - textSize.y ) / 2 } );
            textPos = addVec( textPos, context.startPos );

            context.canvas->AddText(
                ImGui::GetFont(), fontSize + legendFontAdjustement, textPos, color.getUInt32(), label.c_str() );
            context.canvas->AddText(
                ImGui::GetFont(), fontSize + legendFontAdjustement, { textPos.x + 1, textPos.y }, color.getUInt32(),
                label.c_str() );
        }
    };

    struct SpaceColumn : public ColumnModel
    {
        float width() const override { return style()->interQuarterColumnOffsetScaled(); }
        void setJawQuadrant( const JawQuadrant quadrant ) { quadrant_ = quadrant; }
        JawQuadrant quadrant() const { return quadrant_; }
        JawQuadrant quadrant_;
    };

    std::unordered_map<ToothID, MR::Color> toothGuideColorsMap;
    bool doColorizeColumnsAccordingToToothGuides = false;

    void updateToothColors( const std::unordered_map<ToothID, MR::Color>& colorsMap, const bool doColorizeSpecifically )
    {
        this->toothGuideColorsMap = colorsMap;
        this->doColorizeColumnsAccordingToToothGuides = doColorizeSpecifically;
    }

    struct DataColumn : public ColumnModel
    {
        DataColumn() : width_( 0.f ) {}
        float width() const override { return this->dataProvider_ ? width_ : style()->columnMinimumWidthScaled(); }
        void setWidth( const float newWidth ) { width_ = newWidth; }
        void setToothID( const ToothID& tid ) { tid_ = tid; }

        // Objects that may carry a scaling XF (pontics) show no movement values: the elementary
        // translation/rotation decomposition is not meaningful for a scaled object.
        bool allowsScalingXf() const
        {
            if ( const auto& jawPair = DataModel::getActiveJawPair() )
                if ( const auto tooth = DataModel::getTooth( jawPair, tid_ ) )
                    return tooth->allowsScalingXf();
            return false;
        }
        std::optional<std::string> getDisableReason(
            const ToothTransformData* toothData,
            std::function<std::optional<std::string>()> checkWriteAccess = nullptr )
        {
            std::optional<std::string> disableReason;
            if ( checkWriteAccess )
                disableReason = checkWriteAccess();

            if ( const auto& jawPair = DataModel::getActiveJawPair() )
            {
                if ( toothData )
                {
                    const auto tid = toothData->toothId;
                    const auto stageIdx = DataModel::getActiveStageIndex();
                    const auto toothStatus = DataModel::getToothStatus( jawPair, tid );
                    if ( !disableReason && toothStatus == ToothChartStatus::NotExist )
                        disableReason = ToothStatusLabels::name( toothStatus );

                    if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
                    {
                        const auto toothFinalStageIndex = tooth->getStages().getFinalStageIndex();
                        if ( !disableReason )
                        {
                            if ( const auto extractionStage = getToothExtractionStage( jawPair, tid ) )
                                disableReason = ToothStatusLabels::name( ToothChartStatus::Extracted, extractionStage );
                        }
                        if ( !disableReason && !DataModel::isToothPresented( jawPair, tid, stageIdx ) )
                        {
                            disableReason = ToothStatusLabels::name( ToothChartStatus::Extracted );
                        }
                        if ( !disableReason )
                        {
                            const bool isLocked = toothStatus == ToothChartStatus::Locked;
                            if ( isLocked )
                                disableReason = ToothStatusLabels::name( toothStatus );
                        }
                        if ( !disableReason )
                        {
                            if ( toothStatus == ToothChartStatus::LockedFinPos && toothFinalStageIndex == stageIdx )
                                disableReason = ToothStatusLabels::name( toothStatus );
                        }
                        if ( !disableReason )
                        {
                            if ( AppState::getWorkflowMode() == AppState::WorkflowMode::FinalPosition )
                            {
                                // in final position app mode we can't move tooth locked on FiPos
                                if ( toothStatus == ToothChartStatus::LockedFinPos )
                                    disableReason = ToothStatusLabels::name( toothStatus );
                            }
                            else if ( AppState::getWorkflowMode() == AppState::WorkflowMode::Staging )
                            {
                                // in staging app mode we can't move tooth in his final position and after one
                                if ( stageIdx >= toothFinalStageIndex )
                                    disableReason = s_tr(
                                        "In staging offset values only can be edited before tooth final position" );
                            }
                        }
                    }
                }
            }
            return disableReason;
        }
        virtual void draw(
            const CanvasContext& context,
            std::function<std::optional<std::string>()> checkWriteAccess = nullptr ) override
        {
            if ( !dataProvider_ )
                return;

            ToothTransformData* toothData = dataProvider_->toothData( tid_ );
            if ( !toothData )
                return;

            // draw custom background first for a whole column
            const ImVec2 bkStart =
                addVec( cellPos( static_cast<size_t>( RowIdentities::OcclusalTranslationRow ) ), context.startPos );
            ImVec2 bkEnd =
                addVec( cellPos( static_cast<size_t>( RowIdentities::AngulationRotationRow ) ), context.startPos );
            bkEnd.x += cellRect( static_cast<size_t>( RowIdentities::AngulationRotationRow ) ).x;
            bkEnd.y = context.tableBottomLine;

            if ( tid_.isPontic() )
            {
                context.canvas->AddRectFilled( bkStart, bkEnd, style()->ponticColumnColor.getUInt32() );
            }
            else if (
                dataProvider_ && dataProvider_->doColorizeColumnsAccordingToToothGuides &&
                dataProvider_->toothGuideColorsMap.contains( tid_ ) )
            {
                MR::Color cellColor = dataProvider_->toothGuideColorsMap.at( tid_ );
                context.canvas->AddRectFilled( bkStart, bkEnd, cellColor.getUInt32() );
            }
            else if (
                style()->useClassificationGroupsInColoring && toothData->classifiedGroup > 0 &&
                style()->classificationGroupCount > 0 )
            {
                const float multiplier =
                    static_cast<float>( toothData->classifiedGroup ) / style()->classificationGroupCount;
                MR::Color cellColor = style()->guideToothBackgroundColor;
                cellColor *= multiplier;

                context.canvas->AddRectFilled( bkStart, bkEnd, cellColor.getUInt32() );
            }

            // Workaround to postiion tooltips of data cells correctly.
            // Without it tooltips stick to the left-bottom angle
            // TODO: Investigate when reworking offset table design
            drawDummyWindowForTooltipPositioning();

            const bool allowsScaling = allowsScalingXf();
            std::optional<std::string> disableReason = getDisableReason( toothData, checkWriteAccess );
            const bool readOnly = disableReason.has_value() || allowsScaling;

#ifdef VIEWER_ONLY
            // hide write access tooltips in read-only mode in Doctor Viewer
            const std::optional<std::string> disableReasonNoWriteAccess = getDisableReason( toothData );
            if ( AppState::getWorkflowMode() != AppState::WorkflowMode::FinalPosition )
            {
                if ( disableReasonNoWriteAccess.has_value() )
                    disableReason = disableReasonNoWriteAccess;
                else
                    disableReason.reset();
            }
#endif
            // draw cells
            drawDataCell( context, RowIdentities::LegendRow, toothData, readOnly, disableReason, allowsScaling );
            drawDataCell(
                context, RowIdentities::OcclusalTranslationRow, toothData, readOnly, disableReason, allowsScaling );
            drawDataCell(
                context, RowIdentities::MesialTranslationRow, toothData, readOnly, disableReason, allowsScaling );
            drawDataCell(
                context, RowIdentities::BuccalTranslationRow, toothData, readOnly, disableReason, allowsScaling );
            drawDataCell( context, RowIdentities::OwnRotationRow, toothData, readOnly, disableReason, allowsScaling );
            drawDataCell(
                context, RowIdentities::InclinationRotationRow, toothData, readOnly, disableReason, allowsScaling );
            drawDataCell(
                context, RowIdentities::AngulationRotationRow, toothData, readOnly, disableReason, allowsScaling );

            // Highlight column if manual move tool is activated
            if ( auto experimentalCompassPlugin = ExperimentalCompassPlugin::instance() )
            {
                if ( auto tooth =
                         std::dynamic_pointer_cast<DataModel::Tooth>( experimentalCompassPlugin->getPickedObject() ) )
                {
                    if ( tid_ == tooth->getToothID() )
                    {
                        const ImVec2 offset( 1.f, 1.f );
                        const ImVec2 highlightStart =
                            addVec( cellPos( static_cast<size_t>( RowIdentities::LegendRow ) ), context.startPos );

                        constexpr float cThickness = 3.f;
                        context.canvas->AddRect(
                            highlightStart + offset, bkEnd - offset, MR::Color::red().getUInt32(), 0.f, 0, cThickness );
                    }
                }
            }
        }

        void drawDummyWindowForTooltipPositioning()
        {
            ImGui::SetNextWindowBgAlpha( 0.f );
            ImGui::Begin(
                "ToothMovementTable##TooltipHolder", nullptr,
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_AlwaysAutoResize );

            ImGui::End();
        };

        void drawDataCell(
            const CanvasContext& context, const RowIdentities rowIdentity, ToothTransformData* toothData,
            const bool readOnly, const std::optional<std::string>& disableReason, const bool allowsScaling )
        {
            if ( !toothData )
                return;

            const size_t row = static_cast<size_t>( rowIdentity );

            if ( row == 0 || row != editedRow_ || readOnly )
            {
                drawUnselectedCell( context, rowIdentity, toothData, readOnly, disableReason, allowsScaling );
            }
            else
            {
                drawEditCell( context, row, toothData );
            }
        }

        void drawUnselectedCell(
            const CanvasContext& context, const RowIdentities rowIdentity, const ToothTransformData* toothData,
            const bool readOnly, const std::optional<std::string>& disableReason, const bool allowsScaling ) const
        {
            assert( toothData );
            const size_t row = static_cast<size_t>( rowIdentity );

            std::string label;
            auto formatMovementValue = []( float value, bool translation /*true- translation, false- rotation*/,
                                           bool dropUseless, bool& negative )
            {
                int precision =
                    translation ? DataModel::precisionTranslationDefault() : DataModel::precisionRotationDefault();
                negative = std::trunc( value * std::pow( 10, precision ) ) < 0;
                std::string text = Utils::Strings::roundToString( std::abs( value ), "", precision );
                bool useless = text == ( precision == 2 ? "0.00" : "0.0" );

                if ( dropUseless && useless )
                {
                    return std::string();
                }
                if ( negative && ( !useless ) )
                    text = std::string( "- " ) + text;
                return text;
            };

            bool negative = false;
            bool dropUselessValues = style()->hideUselessValues;
            bool hasRootPenetrationThroughTheBone = false;
            switch ( rowIdentity )
            {
            case RowIdentities::LegendRow:
                label = toString( toothData->toothId );
                if ( auto plugin = RootProtrudeOutBoneWatcherPlugin::instance() )
                    hasRootPenetrationThroughTheBone = !allowsScaling && plugin->hasProtrusion( toothData->toothId );
                break;
            case RowIdentities::OcclusalTranslationRow:
                label = formatMovementValue(
                    toothData->extractedTransforms.occlusal.mm(), true, dropUselessValues, negative );
                break;
            case RowIdentities::MesialTranslationRow:
                label = formatMovementValue(
                    toothData->extractedTransforms.mesial.mm(), true, dropUselessValues, negative );
                break;
            case RowIdentities::BuccalTranslationRow:
                label = formatMovementValue(
                    toothData->extractedTransforms.buccal.mm(), true, dropUselessValues, negative );
                break;
            case RowIdentities::OwnRotationRow:
                label = formatMovementValue(
                    toothData->extractedTransforms.rotation.degrees(), false, dropUselessValues, negative );
                break;
            case RowIdentities::InclinationRotationRow:
                label = formatMovementValue(
                    toothData->extractedTransforms.inclination.degrees(), false, dropUselessValues, negative );
                break;
            case RowIdentities::AngulationRotationRow:
                label = formatMovementValue(
                    toothData->extractedTransforms.angulation.degrees(), false, dropUselessValues, negative );
                break;

            default:
                break;
            };

            // Hide movement values for objects that may be scaled: keep only the tooth label in the header.
            if ( allowsScaling && rowIdentity != RowIdentities::LegendRow )
            {
                label.clear();
                negative = false;
            }

            const std::vector<RowIdentities>& treatmentFails = toothData->treatmentRestrictionsFailed;
            const std::vector<RowIdentities>& stageFails = toothData->stageRestrictionsFailed;
            const bool stageRestrictionFailed =
                std::find( stageFails.begin(), stageFails.end(), static_cast<RowIdentities>( row ) ) !=
                stageFails.end();
            const bool treatmentRestrictionFailed =
                std::find( treatmentFails.begin(), treatmentFails.end(), static_cast<RowIdentities>( row ) ) !=
                treatmentFails.end();
            const bool windowHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_AnyWindow );
            if ( row > 0 && isHovered( row ) && !windowHovered )
            {
                // redraw background for hover
                const ImVec2 bkStart = addVec( cellPos( row ), context.startPos );
                const ImVec2 bkEnd = addVec( bkStart, cellRect( row ) );
                context.canvas->AddRectFilled( bkStart, bkEnd, MR::Color::yellow().getUInt32() );

                ImGui::PushStyleColor( ImGuiCol_Text, MR::Color::red().getUInt32() );
                if ( allowsScaling )
                {
                    ImGui::BeginTooltip();

                    // typeName() is an internal type id, so translate it at the display site
                    std::string typeName;
                    if ( const auto& jawPair = DataModel::getActiveJawPair() )
                        if ( const auto tooth = DataModel::getTooth( jawPair, toothData->toothId ) )
                            typeName = s_tr( tooth->typeName() );
                    const std::string tooltipText = fmt::format(
                        f_tr( "{} can be scaled, so the values in the table are not meaningful" ), typeName );
                    ImGui::TextColored( convertToIm( style()->disableReasonColor ), "%s", tooltipText.c_str() );

                    ImGui::EndTooltip();
                }
                else if ( readOnly )
                {
                    if ( disableReason.has_value() )
                    {
                        ImGui::BeginTooltip();
                        ImGui::TextColored(
                            convertToIm( style()->disableReasonColor ), "%s", disableReason.value().c_str() );
                        ImGui::EndTooltip();
                    }
                }
                else
                {
                    ImGui::BeginTooltip();

                    ImGui::TextColored( convertToIm( style()->tableTextColor ), "%s", _tr( "Movement limits:" ) );

                    if ( dataProvider_->stageRestrictionVisible() )
                    {
                        const std::string noteLabel = fmt::format(
                            f_tr( "Per stage: ({}, {})" ),
                            extractElementaryValue( rowIdentity, toothData->stageRestrictions.negativeLimits ),
                            extractElementaryValue( rowIdentity, toothData->stageRestrictions.positiveLimits ) );

                        const MR::Color color =
                            stageRestrictionFailed ? style()->badStageRestrictionColor : style()->tableTextColor;
                        ImGui::TextColored( convertToIm( color ), "%s", noteLabel.c_str() );
                    }
                    // treatment restriction
                    {
                        const std::string noteLabel = fmt::format(
                            f_tr( "Treatment: ({}, {})" ),
                            extractElementaryValue( rowIdentity, toothData->treatmentRestrictions.negativeLimits ),
                            extractElementaryValue( rowIdentity, toothData->treatmentRestrictions.positiveLimits ) );

                        const MR::Color color = treatmentRestrictionFailed ? style()->badTreatmentRestrictionColor
                                                                           : style()->tableTextColor;
                        ImGui::TextColored( convertToIm( color ), "%s", noteLabel.c_str() );
                    }
                    ImGui::EndTooltip();
                }
                ImGui::PopStyleColor();
            }

            // failed restriction marks
            const float restrictionMarkSize = cellHeight( row ) * 0.5f;
            if ( dataProvider_->stageRestrictionVisible() && stageRestrictionFailed )
            {
                ImVec2 pt1 = addVec( cellPos( row ), context.startPos );
                pt1 = addVec( pt1, { 1, 1 } );
                ImVec2 pt2 = { pt1.x, pt1.y + restrictionMarkSize };
                ImVec2 pt3 = { pt1.x + restrictionMarkSize, pt1.y };
                context.canvas->AddTriangleFilled( pt1, pt2, pt3, style()->badStageRestrictionColor.getUInt32() );
            }

            if ( treatmentRestrictionFailed )
            {
                ImVec2 pt1 = addVec( cellPos( row ), context.startPos );
                pt1.x += cellRect( row ).x;
                pt1 = addVec( pt1, { -1, 1 } );
                ImVec2 pt2 = { pt1.x, pt1.y + restrictionMarkSize };
                ImVec2 pt3 = { pt1.x - restrictionMarkSize, pt1.y };
                context.canvas->AddTriangleFilled( pt1, pt2, pt3, style()->badTreatmentRestrictionColor.getUInt32() );
            }

            if ( hasRootPenetrationThroughTheBone )
            {
                ImVec2 pt1 = addVec( cellPos( row ), context.startPos );
                pt1 += ImVec2{ 1, 1 };
                ImVec2 pt2 = { pt1.x, pt1.y + restrictionMarkSize };
                ImVec2 pt3 = { pt1.x + restrictionMarkSize, pt1.y };
                context.canvas->AddTriangleFilled( pt1, pt2, pt3, style()->badStageRestrictionColor.getUInt32() );
                if ( row == 0 && isHovered( row ) && !windowHovered )
                {
                    ImGui::PushStyleColor( ImGuiCol_Text, MR::Color::red().getUInt32() );
                    ImGui::BeginTooltip();

                    ImGui::Text( "%s", _tr( "The tooth protrudes through the bone" ) );

                    ImGui::EndTooltip();
                    ImGui::PopStyleColor();
                }
            }

            const float fontSize = ImGui::GetFontSize();
            const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA( fontSize, FLT_MAX, 0.f, label.c_str() );

            const MR::Color textColor = negative ? style()->tableNegativeValueColor : style()->tableTextColor;
            const MR::Color color = ( row == 0 ) ? style()->titleTextColor() : textColor;

            ImVec2 textPos = cellPos( row );
            textPos = addVec(
                textPos,
                { cellRect( row ).x - style()->textHorizontalMarginScaled() - textSize.x,
                  ( cellRect( row ).y - textSize.y ) / 2 } );
            textPos = addVec( textPos, context.startPos );

            context.canvas->AddText( ImGui::GetFont(), fontSize, textPos, color.getUInt32(), label.c_str() );
        }

        void drawEditCell( const CanvasContext& context, const size_t row, ToothTransformData* toothData )
        {
            if ( !toothData )
                return;

            const ImVec2 bkStart = addVec( cellPos( row ), context.startPos );

            ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0.0f );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 0, 0 ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { scaleScreenPoint( 4.f ), scaleScreenPoint( 2.f ) } );
            ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
            ImGui::SetNextWindowPos( bkStart, ImGuiCond_Always );

            ImGui::SetNextWindowSize( cellRect( row ) );
            ImGui::SetNextWindowSizeConstraints( cellRect( row ), ImVec2( -1, -1 ) );
            ImGui::SetNextWindowBgAlpha( 0.f );
            ImGui::Begin(
                "ToothMovementTable##CellEdit", nullptr,
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_AlwaysAutoResize );
            ImGui::SetWindowPos( bkStart );

            float val = 0.3f;
            const std::string cellFormatTranslation = "%.1f";
            const std::string cellFormatRotation = "%.2f";
            std::string cellFormat = cellFormatTranslation; // translation by default

            val = extractElementaryValue( RowIdentities( row ), toothData->extractedTransforms );

            switch ( row )
            {
            case RowIdentities::OcclusalTranslationRow:
            case RowIdentities::MesialTranslationRow:
            case RowIdentities::BuccalTranslationRow:
                cellFormat = cellFormatTranslation;
                break;
            case RowIdentities::OwnRotationRow:
            case RowIdentities::InclinationRotationRow:
            case RowIdentities::AngulationRotationRow:
                cellFormat = cellFormatRotation;
                break;

            default:
                { // TODO: split the function to avoid issues because of these push/pop actions
                    ImGui::End();
                    ImGui::PopStyleVar( 3 );
                    return;
                }
            };

            ImGui::PushItemWidth( cellRect( row ).x );

            const std::string controlID = fmt::format( "tmt_label_{}_{}", tid_.fdi(), row );
            ImGui::PushID( controlID.c_str() );

            ImGui::InputFloat( "", &val, 0, 0, cellFormat.c_str() );
            if ( ImGui::IsItemDeactivatedAfterEdit() )
            {
                updateModel( val, toothData, row, true );
            }

            ImGui::PopID();
            ImGui::PopItemWidth();
            ImGui::End();
            ImGui::PopStyleVar( 3 );
        }

        int hitTest( const MR::Vector2f& point ) const
        {
            for ( size_t row = 0; row <= 6; ++row )
            {
                const ImVec2 start = cellPos( row );
                const ImVec2 end = addVec( start, cellRect( row ) );

                if ( point.x == std::clamp( point.x, start.x, end.x ) &&
                     point.y == std::clamp( point.y, start.y, end.y ) )
                    return int( row );
            }
            return -1;
        }

        void doEdit( const size_t row, std::function<std::optional<std::string>()> checkWriteAccess = nullptr )
        {
            // Drop previously edited
            if ( row == 0 )
            {
                editedRow_ = 0;
                return;
            }

            if ( !dataProvider_ )
                return;

            if ( allowsScalingXf() )
                return;

            ToothTransformData* toothData = dataProvider_->toothData( tid_ );
            if ( getDisableReason( toothData, checkWriteAccess ).has_value() )
                return;

            editedRow_ = row;
            Logs::info( "Editing movement at row {} at tooth {} ", getMovementTypeName( row ), tid_.fdi() );
        }

        void doScroll(
            const size_t row, const float delta,
            std::function<std::optional<std::string>()> checkWriteAccess = nullptr )
        {
            if ( !dataProvider_ )
                return;

            if ( allowsScalingXf() )
                return;

            ToothTransformData* toothData = dataProvider_->toothData( tid_ );
            if ( getDisableReason( toothData, checkWriteAccess ).has_value() )
                return;

            const bool isTranslation = row == RowIdentities::OcclusalTranslationRow ||
                row == RowIdentities::MesialTranslationRow || row == RowIdentities::BuccalTranslationRow;

            float val = extractElementaryValue( RowIdentities( row ), toothData->extractedTransforms );

            float increment = 0.1f;
            if ( ImGui::GetIO().KeyCtrl ) // normal
            {
                increment = isTranslation ? dataProvider_->editParams().incrementsMM.normal
                                          : dataProvider_->editParams().incrementsDegree.normal;
            }
            else if ( ImGui::GetIO().KeyShift ) // faster
            {
                increment = isTranslation ? dataProvider_->editParams().incrementsMM.fast
                                          : dataProvider_->editParams().incrementsDegree.fast;
            }
            else if ( ImGui::GetIO().KeyAlt ) // slower
            {
                increment = isTranslation ? dataProvider_->editParams().incrementsMM.slow
                                          : dataProvider_->editParams().incrementsDegree.slow;
            }

            val += increment * delta;

            updateModel( val, toothData, row, false );
        }

        void updateModel( float value, ToothTransformData* toothData, const size_t row, bool doProcessWithPogressbar )
        {
            const float maxEnterableMMValue = dataProvider_->editParams().maxEnterableValues.mm;
            const float maxEnterableDegreeValue = dataProvider_->editParams().maxEnterableValues.degree;

            switch ( row )
            {
            case RowIdentities::OwnRotationRow:
            case RowIdentities::InclinationRotationRow:
            case RowIdentities::AngulationRotationRow:
                value = ImClamp( value, -maxEnterableDegreeValue, maxEnterableDegreeValue ); // clamp inadequate values
                break;
            case RowIdentities::OcclusalTranslationRow:
            case RowIdentities::MesialTranslationRow:
            case RowIdentities::BuccalTranslationRow:
            default:
                value = ImClamp( value, -maxEnterableMMValue, maxEnterableMMValue ); // clamp inadequate values
                break;
            };

            switch ( row )
            {
            case RowIdentities::OcclusalTranslationRow:
                toothData->extractedTransforms.occlusal.value = value; // mm
                break;
            case RowIdentities::MesialTranslationRow:
                toothData->extractedTransforms.mesial.value = value; // mm
                break;
            case RowIdentities::BuccalTranslationRow:
                toothData->extractedTransforms.buccal.value = value; // mm
                break;
            case RowIdentities::OwnRotationRow:
                toothData->extractedTransforms.rotation.value = degToRad( value );
                break;
            case RowIdentities::InclinationRotationRow:
                toothData->extractedTransforms.inclination.value = degToRad( value );
                break;
            case RowIdentities::AngulationRotationRow:
                toothData->extractedTransforms.angulation.value = degToRad( value );
                break;
            default:
                return;
            };

            if ( toothData->setter )
            {
                if ( doProcessWithPogressbar )
                {
                    auto setterFunctor = [toothData]()
                    {
                        toothData->setter( toothData->extractedTransforms );
                    };
                    auto setterProgressBarFunction = [setterFunctor]() -> std::function<void()>
                    {
                        return setterFunctor;
                    };

                    MR::ProgressBar::orderWithMainThreadPostProcessing(
                        _tr( "Update TMT table" ), setterProgressBarFunction );
                }
                else
                {
                    toothData->setter( toothData->extractedTransforms );
                }
            }
        }
    private:
        float width_;
        ToothID tid_;
        size_t editedRow_ = 0;
    };

    std::vector<std::shared_ptr<ColumnModel>> columns;
    std::shared_ptr<TeethTransformCache> data;

    void build( std::shared_ptr<TeethTransformCache> teethData )
    {
        columns.clear();
        data = teethData;
        auto legend = std::make_shared<LegendColumn>();
        legend->setDataProvider( this );
        columns.push_back( legend );

        for ( size_t i = 0; i < teethData->teethData.size(); i++ )
        {
            const auto& indices = teethData->quadrantIndices;
            for ( const auto& index : indices )
                if ( index.first == i )
                {
                    auto column = std::make_shared<SpaceColumn>();
                    column->setDataProvider( this );
                    column->setJawQuadrant( index.second );
                    columns.push_back( column );
                    break;
                }

            auto dataColumn = std::make_shared<DataColumn>();
            dataColumn->setDataProvider( this );
            dataColumn->setToothID( teethData->teethData[i].toothId );
            columns.push_back( dataColumn );
        }
    }

    bool stageRestrictionVisible() const { return data->cacheMode != TeethTransforms::InitialToFinal; }

    void adjustViewport( const ImVec2& startPos, const ImVec2& finPos )
    {
        const float viewportWidth = finPos.x - startPos.x;
        float nonDataColumnWidth = 0.f;
        size_t dataColumnsCount = 0;

        // Data cells get no say in the sum: they hold the width of the previous viewport,
        // and a wider one would never let the table shrink back
        for ( const auto& column : columns )
        {
            if ( std::dynamic_pointer_cast<DataColumn>( column ) )
                dataColumnsCount++;
            else
                nonDataColumnWidth += column->width();
        }

        const float tableCellWidth =
            dataColumnsCount > 0 ? std::max( viewportWidth - nonDataColumnWidth, 0.f ) / dataColumnsCount : 0.f;

        // update data cells width
        float columnPosition = 0.f;
        for ( const auto& column : columns )
        {
            column->setPosition( columnPosition );
            if ( auto dataCell = std::dynamic_pointer_cast<DataColumn>( column ) )
                dataCell->setWidth( tableCellWidth );

            columnPosition += column->width();
        }
    }

    void updateHover( const MR::Vector2f mousePos )
    {
        int rowHovered = -1;
        for ( const auto& columnPtr : columns )
        {
            if ( const auto& dataColumn = std::dynamic_pointer_cast<TeethTransformViewModel::DataColumn>( columnPtr ) )
            {
                const auto hit = dataColumn->hitTest( mousePos );
                if ( hit >= 0 )
                    rowHovered = hit;
                dataColumn->doHover( hit );
            }
        }
        for ( const auto& columnPtr : columns )
        {
            if ( const auto& dataColumn =
                     std::dynamic_pointer_cast<TeethTransformViewModel::LegendColumn>( columnPtr ) )
            {
                dataColumn->doHover( rowHovered );
            }
        }
    };
};

TeethMovementTableWidget::TeethMovementTableWidget() : PluginParent( "Teeth Movement Table" )
{
    sInstance = this;
    viewport_ = { { 0, 0 }, { 0, 0 } };
    mode_ = TeethTransforms::ToothTransformDeltaMode::InitialToFinal;
}

TeethMovementTableWidget::~TeethMovementTableWidget()
{
    sInstance = nullptr;
}

TeethMovementTableWidget* TeethMovementTableWidget::instance()
{
    return sInstance;
}

std::string TeethMovementTableWidget::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    if ( DataModel::getActiveJawPair()->getCaseType() == Utils::CaseType::Retainer )
        return "Not available for current case type";

    if ( ImGuiHelpers::isCompactMode() )
        return s_tr( NOT_AVAILABLE_IN_COMPACT_MODE );

    return {};
}

void TeethMovementTableWidget::initialize()
{}

void TeethMovementTableWidget::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::JawPairChanged || event.type() == Event::Type::TeethStagingChanged ||
                 event.type() == Event::Type::StageChanged || event.type() == Event::Type::TeethMeshChanged ||
                 sAddsOrRemovesTooth( event ) )
            {
                syncCache_();
            }
        },
        boost::signals2::at_back );
}

bool TeethMovementTableWidget::onSmilePluginEnable_()
{
    checkWriteAccess_ = [this]()
    {
        std::optional<std::string> disableReason;

        int activeStage = DataModel::StageController::instance().getActive().index;
        int initStage = DataModel::StageController::instance().getInitial().index;

        if ( const auto checkRevisionEditable = DataModel::checkRevisionEditable( DataModel::getActiveJawPair() );
             !checkRevisionEditable )
        {
            disableReason = checkRevisionEditable.error();
        }
        else if ( const auto checkTableEditable = sCheckTableEditable(); !checkTableEditable )
        {
            disableReason = checkTableEditable.error();
        }
        else if (
            AppState::getWorkflowMode() != AppState::WorkflowMode::FinalPosition &&
            mode_ == TeethTransforms::ToothTransformDeltaMode::InitialToFinal )
        {
            disableReason = s_tr( "Final stage edit is locked" );
        }
        else
        {
            if ( activeStage == initStage &&
                 ( mode_ == TeethTransforms::ToothTransformDeltaMode::PreviousToActive ||
                   mode_ == TeethTransforms::ToothTransformDeltaMode::InitialToActive ) )
            {
                disableReason = s_tr( "Initial stage edit forbidden" );
            }
            else if ( const auto animationPlugin = AnimationPlugin::instance(); animationPlugin->isAnimatingActive() )
            {
                disableReason = s_tr( "Animation is active" );
            }
        }
        return disableReason;
    };
    syncCache_();

    auto teethColorizerPlugin = TeethColorizerPlugin::instance();
    if ( teethColorizerPlugin && teethColorizerPlugin->isActive() )
    {
        teethColorizerPlugin->enable( false );
        teethColorizerPlugin->enable( true );
    }

    return true;
}

void TeethMovementTableWidget::disconnectDataOnDisable_()
{
    checkWriteAccess_ = nullptr;
    dataConnection_.disconnect();
}

bool TeethMovementTableWidget::onSmilePluginDisable_()
{
    cache_ = nullptr;
    model_ = nullptr;
    return true;
}

void TeethMovementTableWidget::syncCache_()
{
    if ( !cache_ )
        cache_ = std::make_shared<TeethTransformCache>();

    cache_->rebuildCache( getMode(), clinicalAxes_ );

    if ( !model_ )
    {
        model_ = std::make_shared<TeethTransformViewModel>();
    }
    model_->build( cache_ );
    model_->adjustViewport( convertToIm( viewport_.min ), convertToIm( viewport_.max ) );
    model_->updateHover( mouse_ );
    cache_->classifyGroup( model_->style().classificationGroupCount );
}

bool TeethMovementTableWidget::isEditable_() const
{
    if ( checkWriteAccess_ )
        return !checkWriteAccess_().has_value();
    return true;
}

float TeethMovementTableWidget::desiredHeight() const
{
    return 180.0f * MR::UI::scale();
}

void TeethMovementTableWidget::setViewport( const MR::Box2f& viewport )
{
    viewport_ = viewport;
    if ( cache_ )
        cache_->rebuildCache( getMode(), clinicalAxes_ );

    if ( model_ )
    {
        model_->adjustViewport( convertToIm( viewport_.min ), convertToIm( viewport_.max ) );
        cache_->classifyGroup( model_->style().classificationGroupCount );
    }
}

void TeethMovementTableWidget::refresh()
{
    syncCache_();
}

void TeethMovementTableWidget::setClinicalAxes( const bool clinicalAxes )
{
    if ( clinicalAxes_ == clinicalAxes )
        return;
    clinicalAxes_ = clinicalAxes;
    Logs::info(
        "Movement table axes: {}", clinicalAxes_ ? "real (dental axes from tooth center)" : "current (compass)" );
    // a table that is not shown is read anew as it opens
    if ( cache_ )
        syncCache_();
}

bool TeethMovementTableWidget::canSwitchAxes() const
{
    // BottomPanelController enables the table exactly while its panel is the one shown
    if ( !isActive() )
        return false;

    // clinical axes are dental axes of tooth from its centre, read along axes of basis: compass axes read
    // otherwise once they start elsewhere, are laid along jaw, or write translation along axes of moved tooth
    const auto axes = ToothAxes::get();
    if ( axes.origin != TeethTransforms::ToothMovementBasisOrigin::Center ||
         axes.basis == TeethTransforms::ToothMovementBasis::Absolute )
        return true;
    if ( axes.basis == TeethTransforms::ToothMovementBasis::Current )
        return axes.translationInTargetBasis;

    // Initial axes are current ones carried by initial transform of tooth: same until a tooth has one
    const auto teeth = DataModel::getTeeth( DataModel::getActiveJawPair() );
    return std::any_of(
        teeth.begin(), teeth.end(),
        []( const auto& tooth ) { return ( *tooth )->getStages().getInitialXf() != MR::AffineXf3f{}; } );
}

void TeethMovementTableWidget::setMode( const TeethTransforms::ToothTransformDeltaMode mode )
{
    if ( mode_ != mode )
    {
        mode_ = mode;
        Logs::info( "Tooth movement mode {} enabled", TeethTransforms::modeToText( getMode() ) );
        syncCache_();
    }
}

TeethTransforms::ToothTransformDeltaMode TeethMovementTableWidget::getMode() const
{
    return mode_;
}

void TeethMovementTableWidget::setRestrictionsAction(
    const std::string& caption, const std::string& tooltip, std::function<void()> action,
    std::function<RestrictionsNote()> note /*= {}*/ )
{
    restrictionsActionCaption_ = caption;
    restrictionsActionTooltip_ = tooltip;
    restrictionsAction_ = std::move( action );
    restrictionsNote_ = std::move( note );
}

void TeethMovementTableWidget::updateToothColors(
    const std::unordered_map<ToothID, MR::Color>& toothGuideColorsMap,
    const bool doColorizeColumnsAccordingToToothGuides )
{
    if ( model_ )
        model_->updateToothColors( toothGuideColorsMap, doColorizeColumnsAccordingToToothGuides );
}

void TeethMovementTableWidget::preDraw_()
{
    if ( ( viewport_.size().x * viewport_.size().y < 1.f ) || ( !cache_ ) || ( !model_ ) )
        return; // do not draw on a collapsed view

    auto drawList = ImGui::GetBackgroundDrawList();
    ImVec2 startPos = addVec( MR::ImGuiMV::GetMainViewportShift(), convertToIm( viewport_.min ) );
    ImVec2 finPos = addVec( MR::ImGuiMV::GetMainViewportShift(), convertToIm( viewport_.max ) );

    auto& style = model_->style();

    // background
    drawList->PushClipRect( startPos, finPos );
    drawList->AddRectFilled( startPos, finPos, style.backgroundColor().getUInt32() );

    // draw header
    drawList->AddRectFilled(
        startPos, { finPos.x, startPos.y + style.headerHeightScaled() }, style.titleBarColor().getUInt32() );

    // draw right half of the background
    ImVec2 backgroundMiddlePoint = { startPos.x, startPos.y + style.headerHeightScaled() };
    for ( const auto& columnPtr : model_->columns )
    {
        if ( const auto& spacer = std::dynamic_pointer_cast<TeethTransformViewModel::SpaceColumn>( columnPtr ) )
        {
            if ( spacer->quadrant() == JawQuadrant::LowerRight )
            {
                backgroundMiddlePoint.x = startPos.x + spacer->position() + spacer->width() / 2;
                break;
            }
        }
    }

    // vertical measurements
    ImVec2 lowerInterrowOffset = { 0, 3 * style.rowHeightScaled() + style.interRowOffsetScaled() };
    ImVec2 interrowStart;
    interrowStart.x = startPos.x;
    interrowStart.y = startPos.y + style.headerHeightScaled() + ( 4 /*Rot() row*/ - 1 ) * style.rowHeightScaled() +
        style.interRowOffsetScaled() / 2;
    ImVec2 interrowEnd = { finPos.x, interrowStart.y };

    drawList->AddRectFilled(
        backgroundMiddlePoint, { finPos.x, interrowStart.y + lowerInterrowOffset.y },
        style.upperJawBackgroundColor.getUInt32() );

    // draw table
    CanvasContext ctx;
    ctx.canvas = drawList;
    ctx.startPos = startPos;
    ctx.finPos = finPos;
    ctx.tableBottomLine = interrowStart.y + lowerInterrowOffset.y;

    for ( const auto& columnPtr : model_->columns )
        columnPtr->draw( ctx, checkWriteAccess_ );

    // draw horizontal interrow line
    drawList->AddLine( interrowStart, interrowEnd, style.interRowLineColor.getUInt32(), scaleScreenPoint( 2.f ) );

    // draw vertical delimeters
    for ( const auto& columnPtr : model_->columns )
    {
        if ( const auto spacer = std::dynamic_pointer_cast<TeethTransformViewModel::SpaceColumn>( columnPtr ) )
        {
            float point = 1.f;
            if ( spacer->quadrant() == JawQuadrant::UpperRight )
            {
                point = style.verticalLegendDelimiterWidthScaled();
            }
            else if ( spacer->quadrant() == JawQuadrant::LowerRight )
            {
                point = style.verticalJawsDelimiterWidthScaled();
            }

            float lineWidth = scaleScreenPoint( point );

            ImVec2 lineStart =
                addVec( startPos, { spacer->position() + spacer->width() / 2, style.headerHeightScaled() } );
            ImVec2 lineEnd = { lineStart.x, interrowStart.y + lowerInterrowOffset.y };

            drawList->AddLine( lineStart, lineEnd, style.interColumnLineColor.getUInt32(), lineWidth );
        }
    }

    // draw undertable interrow line
    drawList->AddLine(
        addVec( interrowStart, lowerInterrowOffset ), addVec( interrowEnd, lowerInterrowOffset ),
        style.interRowLineColor.getUInt32(), scaleScreenPoint( 2.f ) );

    // draw mode selector and restrictions block
    {
        const auto startSelectorWindowY = interrowStart.y + lowerInterrowOffset.y + scaleScreenPoint( 2.f );

        const ImVec2 selectorWindowSize = {
            finPos.x - startPos.x - style.modeControlOffsetScaled(), finPos.y - startSelectorWindowY };
        const ImVec2 selectorPos = { startPos.x + style.modeControlOffsetScaled(), startSelectorWindowY };

        const MR::Vector2f buttonRect = {
            style.modeControlWidthScaled(), std::min( style.modeControlHeightScaled(), selectorWindowSize.y ) };

        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { scaleScreenPoint( 10.f ), 0.f } );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { 0.f, 0.f } );
        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, { 0.f, ( buttonRect.y - style.modeControlHeightScaled() ) * .5f } );

        // Attach to the main viewport so the window isn't reassigned to another monitor's platform
        // viewport and clamped off-screen when the app is moved to a second display.
        ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
        ImGui::SetNextWindowPos( selectorPos, ImGuiCond_Always );
        ImGui::SetNextWindowSize( selectorWindowSize, ImGuiCond_Always );

        // The table itself is painted on the background draw list, so a plugin dialog covers it. This strip
        // is a window and would rise over that dialog when clicked, unless it is told never to rise.
        ImGui::Begin(
            "ToothMovementTable##ModeSelector", nullptr,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoBringToFrontOnFocus );
        // A window joins the list at the front, so the flag above keeps the strip down only from the second
        // opening of the table on. The first one has to be put behind the dialogs by hand.
        if ( ImGui::IsWindowAppearing() )
            ImGui::BringWindowToDisplayBack( ImGui::GetCurrentWindow() );

        auto setModeButton = [&]( TeethTransforms::ToothTransformDeltaMode mode, const char* tooltip = nullptr,
                                  const char* disableReason = nullptr, bool alwaysLockedInStaging = true )
        {
            const std::string& label = s_tr( TeethTransforms::modeToText( mode ) );
            int modeValue = (int)getMode();
            const auto& stageController = DataModel::StageController::instance();
            if ( AppState::getWorkflowMode() == AppState::WorkflowMode::Staging &&
                 ( alwaysLockedInStaging || stageController.getActive().index == stageController.getInitial().index ||
                   stageController.getActive().index == stageController.getFinal().index ) )
            {
                // the lock is drawn smaller than the 16 of the other icons, as the design has it
                const float lockSide = 12.f * MR::UI::scale();
                if ( SI::UI::buttonIconicUniqueSvg(
                         SI::UI::ButtonType::Standard, "offset_table_mode_locked.svg", { lockSide, lockSide },
                         label.c_str(), buttonRect, modeValue, (int)mode,
                         _tr( "Editing the final stage is locked in Staging. Switch to Final Position to make "
                              "changes." ) ) )
                {
                    setMode( mode );
                }
            }
            else
            {
                if ( SI::UI::buttonUnique(
                         SI::UI::ButtonType::Standard, label.c_str(), buttonRect, modeValue, (int)mode, tooltip,
                         disableReason ) )
                {
                    setMode( mode );
                }
            }
        };

        const bool finalPosActive = AppState::getWorkflowMode() == AppState::WorkflowMode::FinalPosition;
        const std::string modeButtonDisableReasonStr =
            finalPosActive ? s_tr( "Disabled in Final Position" ) : std::string{};
        const char* modeButtonDisableReason = modeButtonDisableReasonStr.c_str();
        ImGui::SameLine();
        setModeButton(
            TeethTransforms::ToothTransformDeltaMode::InitialToActive, nullptr, modeButtonDisableReason, false );
        ImGui::SameLine();
        setModeButton( TeethTransforms::ToothTransformDeltaMode::InitialToFinal );
        ImGui::SameLine();
        setModeButton(
            TeethTransforms::ToothTransformDeltaMode::PreviousToActive, nullptr, modeButtonDisableReason, false );
        // SameLine is its own to call: it draws nothing while the axes do not differ
        drawAxesSwitcher_( buttonRect.y );
#ifndef VIEWER_ONLY
        drawRestrictionsPresetSelection_( finPos.x );
#endif

        ImGui::End();
        ImGui::PopStyleVar( 3 );
    }

    drawList->PopClipRect();
}

void TeethMovementTableWidget::drawAxesSwitcher_( const float heightScaled )
{
    // nothing to choose between while compass stands on the clinical axes themselves: both read the same
    if ( !canSwitchAxes() )
        return;

    // What Current reads in is told by the basis chosen, not by where the control stands: a sentence of its
    // own for each basis and for each origin
    const auto axes = ToothAxes::get();
    // translation along axes of moved tooth: movement read in axes of tooth where it stands now. Rotation from
    // one position to another has one matrix in axes of either, so angles are the same
    const bool translationInCurrentBasis =
        axes.basis == TeethTransforms::ToothMovementBasis::Current && axes.translationInTargetBasis;
    // origin is point of tooth where basis is taken: at initial stage for Initial, before any movement else
    const bool atInitialStage = axes.basis == TeethTransforms::ToothMovementBasis::Initial;

    std::string currentTooltip;
    if ( translationInCurrentBasis )
        currentTooltip = s_tr( "Movement relative to the current basis of the dental axes of the tooth." );
    else
    {
        switch ( axes.basis )
        {
        case TeethTransforms::ToothMovementBasis::Current:
            currentTooltip = s_tr( "Movement relative to the basis of the dental axes of the tooth." );
            break;
        case TeethTransforms::ToothMovementBasis::Initial:
            currentTooltip = s_tr(
                "Movement relative to the initial basis of the dental axes: the dental axes of the tooth at the "
                "initial stage." );
            break;
        case TeethTransforms::ToothMovementBasis::Absolute:
            currentTooltip = s_tr(
                "Movement relative to the absolute basis of the dental axes: the dental axes of the tooth turned "
                "so their occlusal axis is that of the whole jaw." );
            break;
        }
    }
    currentTooltip += '\n';
    switch ( axes.origin )
    {
    case TeethTransforms::ToothMovementBasisOrigin::Center:
        currentTooltip += translationInCurrentBasis
            ? s_tr( "The basis origin is the tooth center where the tooth stands now." )
            : atInitialStage ? s_tr( "The basis origin is the tooth center on the initial stage." )
                             : s_tr( "The basis origin is the tooth center before moving." );
        break;
    case TeethTransforms::ToothMovementBasisOrigin::Root:
        currentTooltip += translationInCurrentBasis
            ? s_tr( "The basis origin is the root bottom where the tooth stands now." )
            : atInitialStage ? s_tr( "The basis origin is the root bottom on the initial stage." )
                             : s_tr( "The basis origin is the root bottom before moving." );
        break;
    case TeethTransforms::ToothMovementBasisOrigin::Crown:
        currentTooltip += translationInCurrentBasis
            ? s_tr( "The basis origin is the crown top where the tooth stands now." )
            : atInitialStage ? s_tr( "The basis origin is the crown top on the initial stage." )
                             : s_tr( "The basis origin is the crown top before moving." );
        break;
    case TeethTransforms::ToothMovementBasisOrigin::Mesial:
        currentTooltip += translationInCurrentBasis
            ? s_tr( "The basis origin is the mesial edge where the tooth stands now." )
            : atInitialStage ? s_tr( "The basis origin is the mesial edge on the initial stage." )
                             : s_tr( "The basis origin is the mesial edge before moving." );
        break;
    case TeethTransforms::ToothMovementBasisOrigin::Distal:
        currentTooltip += translationInCurrentBasis
            ? s_tr( "The basis origin is the distal edge where the tooth stands now." )
            : atInitialStage ? s_tr( "The basis origin is the distal edge on the initial stage." )
                             : s_tr( "The basis origin is the distal edge before moving." );
        break;
    }

    // Real is told in the words of Current, so that the two are read side by side
    const std::string realTooltip = s_tr( "Movement relative to the basis of the dental axes of the tooth." ) + '\n' +
        s_tr( "The basis origin is the tooth center before moving." ) + '\n' +
        s_tr( "Clinical restrictions, staging and automatic attachments count in these numbers." );

    // Real stands first, as the task names them: 0 = clinical axes, 1 = compass ones
    const std::vector<std::string> labels{ s_tr( "Real" ), s_tr( "Current" ) };
    const std::vector<std::string> tooltips{ realTooltip, currentTooltip };
    int value = clinicalAxes_ ? 0 : 1;
    ImGui::SameLine();
    // unscaled, as modeSwitcher takes it
    const MR::Vector2f size{
        SI::UI::segmentedSwitcherPreferredWidth( labels ) / MR::UI::scale(), heightScaled / MR::UI::scale() };
    if ( SI::UI::modeSwitcher( "##MovementTableAxes", labels, value, size, {}, tooltips ) )
        setClinicalAxes( value == 0 );

    // The warning of the design while the table reads in compass axes: numbers on screen are not the ones
    // the tools below count in, and the tooltip says which tools. Right of the switcher, so that the
    // switcher stays where it is when the warning comes and goes
    if ( clinicalAxes_ )
        return;
    ImGui::SameLine();
    ImGuiHelpers::alignItemToRowCenter( heightScaled, SI::UI::cHintIconHeightUnscaled * MR::UI::scale() );
    ImGuiHelpers::icon( SI::UI::cWarningIcon, SI::UI::cHintIconHeightUnscaled );
    // every tool named here was found to read movement in default ToothMovementAxes, whatever ToothAxes says
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "The tools below always count relative to the real dental basis (Real) - the dental axes of each tooth "
             "with the origin at its center - so their numbers may differ from the ones shown here:\n"
             "- Clinical restrictions: the limit marks in this table and Fit within limits\n"
             "- Staging: strategies, Resolve Collisions, the stage chart and its key point values\n"
             "- Automatic placement of attachments and its presets\n"
             "- Tooth Guides and Movement Colors\n"
             "- The limits of Arch expand / shrink in Smart mode\n"
             "- Movements written by Export\n\n"
             "Switch to Real to see the numbers these tools go by." ) );
}

void TeethMovementTableWidget::drawRestrictionsPresetSelection_( const float finPosX )
{
    const auto comboSelectionWidth = []( const std::vector<std::string>& presetNames )
    {
        float maxWidth = 0.f;
        for ( const auto& name : presetNames )
        {
            float nameWidth = ImGui::CalcTextSize( name.c_str() ).x;
            if ( maxWidth < nameWidth )
            {
                maxWidth = nameWidth;
            }
        }
        return std::max( 100.f * MR::UI::scale(), maxWidth + scaleScreenPoint( 40.f ) );
    };

    const std::vector<std::string> stagePresetNames = DataModel::readStageRestrictionPresetNames();
    if ( stageRestrictionsPresetNumber_ == -1 )
    {
        const auto& treatmentPlanStrategy =
            MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
        const std::string selectedPresetName = treatmentPlanStrategy.defaultStageRestrictionsPreset;

        int i = 0;
        for ( const auto& presetName : stagePresetNames )
        {
            if ( presetName == selectedPresetName )
            {
                stageRestrictionsPresetNumber_ = i;
                writeStageRestrictionsToJawPair_( presetName );
                break;
            }
            i++;
        }
    }

    if ( stageRestrictionsPresetNumber_ >= stagePresetNames.size() )
    {
        stageRestrictionsPresetNumber_ = 0;
    }

    const std::vector<std::string> treatmentpresetNames = DataModel::readTreatmentRestrictionPresetNames();

    if ( treatmentRestrictionsPresetNumber_ == -1 )
    {
        const auto& treatmentPlanStrategy =
            MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
        const std::string selectedPresetName = treatmentPlanStrategy.defaultTreatmentRestrictionsPreset;

        int i = 0;
        for ( const auto& presetName : treatmentpresetNames )
        {
            if ( presetName == selectedPresetName )
            {
                treatmentRestrictionsPresetNumber_ = i;
                writeTreatmentRestrictionsToJawPair_( presetName );
                break;
            }
            i++;
        }
    }

    if ( treatmentRestrictionsPresetNumber_ >= treatmentpresetNames.size() )
    {
        treatmentRestrictionsPresetNumber_ = 0;
    }

    ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { scaleScreenPoint( 5.f ), scaleScreenPoint( 1.f ) } );

    // The button of the tool that is open, as wide as its own caption, and the note it stands beside;
    // nothing is reserved without one
    const float actionWidth = restrictionsAction_
        ? ImGuiHelpers::calcButtonWidth(
              restrictionsActionCaption_, 0.f, SI::UI::getStyleButton( SI::UI::ButtonType::Secondary ) )
        : 0.f;
    const auto note = restrictionsAction_ && restrictionsNote_ ? restrictionsNote_() : RestrictionsNote{};
    const bool noteShown = !note.iconFile.empty();
    const MR::Vector2f noteSize =
        noteShown ? SI::UI::notePlateSize( note.iconFile, note.prefix, note.count, note.text ) : MR::Vector2f{};

    const float stageComboWidth = comboSelectionWidth( stagePresetNames );
    const std::string stageComboPreviewStr = s_tr( "Stage Restrictions" );
    const char* stageComboPreview = stageComboPreviewStr.c_str();
    const float stageLabelWidth = ImGui::CalcTextSize( stageComboPreview ).x;

    const float treatmentComboWidth = comboSelectionWidth( treatmentpresetNames );
    const std::string treatmentComboPreviewStr = s_tr( "Treatment Restrictions" );
    const char* treatmentComboPreview = treatmentComboPreviewStr.c_str();
    const float treatmentLabelWidth = ImGui::CalcTextSize( treatmentComboPreview ).x;

    ImGui::SameLine();

    const auto cursorPos = ImGui::GetCursorScreenPos();
    float actionTableWidth = restrictionsAction_ ? actionWidth + 2 * ImGui::GetStyle().CellPadding.x : 0.f;
    if ( noteShown )
        actionTableWidth += noteSize.x + 2 * ImGui::GetStyle().CellPadding.x;
    // Nothing reserved at the right end beyond the padding every window of ours keeps
    const auto tableWidth = actionTableWidth + stageComboWidth + stageLabelWidth + treatmentComboWidth +
        treatmentLabelWidth + 4 * ImGui::GetStyle().CellPadding.x + ImGui::GetStyle().WindowPadding.x;

    if ( cursorPos.x + tableWidth < finPosX )
    {
        ImGui::SetCursorScreenPos( { finPosX - tableWidth, cursorPos.y } );
    }

    const int columnCount = 2 + ( restrictionsAction_ ? 1 : 0 ) + ( noteShown ? 1 : 0 );
    if ( ImGui::BeginTable(
             "RestrictionsTable##OffsetTable", columnCount,
             ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings ) )
    {
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( scaleScreenPoint( 4 ), scaleScreenPoint( 4 ) ) );
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( scaleScreenPoint( 4 ), scaleScreenPoint( 4 ) ) );

        // The combos stand first in the line whatever their place in it: a combo of MeshLib is as tall
        // as its own padding makes it, and the cells left of them are centred on the height it really
        // came to rather than on one worked out here
        const int noteColumn = 0;
        const int buttonColumn = noteShown ? 1 : 0;
        const int stageColumn = ( noteShown ? 1 : 0 ) + ( restrictionsAction_ ? 1 : 0 );
        const float buttonHeight = scaleScreenPoint( cRestrictionsRowHeightUnscaled );
        ImGui::TableNextRow();

        // Stage Restrictions
        ImGui::TableSetColumnIndex( stageColumn );
        ImGui::SetNextItemWidth( stageComboWidth );

        if ( SI::UI::combo( stageComboPreview, &stageRestrictionsPresetNumber_, stagePresetNames ) )
        {
            const auto& stageRestrictionsPresets =
                MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">()
                    .stageRestrictions;

            const std::string& selectedType = stagePresetNames[stageRestrictionsPresetNumber_];
            for ( const auto& [type, stageRestrictionsPreset] : stageRestrictionsPresets )
            {
                if ( type == selectedType )
                {
                    writeStageRestrictionsToJawPair_( type );
                    syncCache_();
                }
            }
            Logs::info( "Stage Restrictions combo pressed, select: {}", selectedType );
        }

        const float comboHeight = ImGui::GetItemRectSize().y;

        // Treatment Restrictions
        ImGui::TableSetColumnIndex( stageColumn + 1 );
        ImGui::SetNextItemWidth( treatmentComboWidth );

        if ( SI::UI::combo( treatmentComboPreview, &treatmentRestrictionsPresetNumber_, treatmentpresetNames ) )
        {
            const auto& treatmentRestrictionsPresets =
                MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">()
                    .treatmentRestrictions;

            const std::string& selectedType = treatmentpresetNames[treatmentRestrictionsPresetNumber_];
            for ( const auto& [type, treatmentRestrictionsPreset] : treatmentRestrictionsPresets )
            {
                if ( type == selectedType )
                {
                    writeTreatmentRestrictionsToJawPair_( type );
                    syncCache_();
                }
            }
            Logs::info( "Treatment Restrictions combo pressed, select: {}", selectedType );
        }

        // What the tool has to say about the case, left of the button that mends it
        if ( noteShown )
        {
            ImGui::TableSetColumnIndex( noteColumn );
            ImGuiHelpers::alignItemToRowCenter( comboHeight, noteSize.y );
            SI::UI::notePlate( note.iconFile, note.prefix, note.count, note.text, note.iconColor );
        }

        // The button of the tool, left of the presets it works with
        if ( restrictionsAction_ )
        {
            ImGui::TableSetColumnIndex( buttonColumn );
            ImGuiHelpers::alignItemToRowCenter( comboHeight, buttonHeight );
            if ( SI::UI::button(
                     SI::UI::ButtonType::Secondary, restrictionsActionCaption_.c_str(), { actionWidth, buttonHeight },
                     restrictionsActionTooltip_.c_str(), note.buttonDisableReason.c_str() ) )
            {
                restrictionsAction_();
            }
        }
        ImGui::PopStyleVar( 2 );

        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

void TeethMovementTableWidget::writeStageRestrictionsToJawPair_( const std::string& presetName ) const
{
    const auto stageRestrictions = DataModel::readStageRestrictions( presetName );
    if ( stageRestrictions.has_value() )
    {
        const auto& activeJawPair = DataModel::getActiveJawPair();
        if ( activeJawPair )
        {
            activeJawPair->setStageRestrictions( stageRestrictions.value() );
        }
    }
}

void TeethMovementTableWidget::writeTreatmentRestrictionsToJawPair_( const std::string& presetName ) const
{
    const auto treatmentRestrictions = DataModel::readTreatmentRestrictions( presetName );
    if ( treatmentRestrictions.has_value() )
    {
        const auto& activeJawPair = DataModel::getActiveJawPair();
        if ( activeJawPair )
        {
            activeJawPair->setTreatmentRestrictions( treatmentRestrictions.value() );
        }
    }
}

bool TeethMovementTableWidget::onMouseDown_( MR::MouseButton button, [[maybe_unused]] int modifier )
{
    if ( button != MR::MouseButton::Left )
        return false;

    if ( !isActive() )
        return false;

    if ( model_ && isEditable_() )
    {
        size_t editedColumnIdx = 0;
        size_t editedRow_Idx = 0;

        for ( size_t columnIdx = 0; columnIdx < model_->columns.size(); ++columnIdx )
        {
            if ( const auto& dataColumn =
                     std::dynamic_pointer_cast<TeethTransformViewModel::DataColumn>( model_->columns[columnIdx] ) )
            {
                const int hitTest = dataColumn->hitTest( mouse_ );
                if ( hitTest > 0 )
                {
                    editedColumnIdx = columnIdx;
                    editedRow_Idx = dataColumn->hitTest( mouse_ );
                    break;
                }
            }
        }

        if ( editedColumnIdx != 0 && editedRow_Idx != 0 )
        {
            for ( size_t columnIdx = 0; columnIdx < model_->columns.size(); ++columnIdx )
            {
                const auto& dataColumn =
                    std::dynamic_pointer_cast<TeethTransformViewModel::DataColumn>( model_->columns[columnIdx] );

                if ( dataColumn )
                {
                    if ( columnIdx == editedColumnIdx )
                    {
                        dataColumn->doEdit( editedRow_Idx );
                    }
                    else
                    {
                        dataColumn->doEdit( 0 );
                    }
                }
            }
        }
    }

    return isMouseInsideViewport_(); // do not propagate mouse signals when mouse is inside widget
}

bool TeethMovementTableWidget::onMouseUp_( [[maybe_unused]] MR::MouseButton button, [[maybe_unused]] int modifier )
{
    if ( !isActive() )
        return false;

    return isMouseInsideViewport_(); // do not propagate mouse signals when mouse is inside widget
}

bool TeethMovementTableWidget::onMouseMove_( int mouseX, int mouseY )
{
    if ( !isActive() )
        return false;

    mouse_ = { (float)mouseX - viewport_.min.x, (float)mouseY - viewport_.min.y };

    if ( model_ )
    {
        model_->updateHover( mouse_ );
    }

    return isMouseInsideViewport_(); // do not propagate mouse signals when mouse is inside widget
}

bool TeethMovementTableWidget::onMouseScroll_( float delta )
{
    if ( !isActive() )
        return false;

    const bool shortcutPressed = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift || ImGui::GetIO().KeyAlt;

    if ( model_ && shortcutPressed && isEditable_() )
    {
        for ( const auto& columnPtr : model_->columns )
        {
            if ( const auto& dataColumn = std::dynamic_pointer_cast<TeethTransformViewModel::DataColumn>( columnPtr ) )
            {
                const int hitTest = dataColumn->hitTest( mouse_ );
                if ( hitTest > 0 )
                {
                    dataColumn->doScroll( dataColumn->hitTest( mouse_ ), delta );
                }
            }
        }
    }

    return isMouseInsideViewport_(); // do not propagate mouse signals when mouse is inside widget
}

bool TeethMovementTableWidget::isMouseInsideViewport_() const
{
    const MR::Vector2f viewportSize = viewport_.max - viewport_.min;
    if ( MR::Vector2f( 0.f, 0.f ) < mouse_ && mouse_ < viewportSize )
    {
        return true;
    }
    else
    {
        return false;
    }
}

#ifndef PATIENT_VIEWER
MR_REGISTER_RIBBON_ITEM( TeethMovementTableWidget )
#endif
