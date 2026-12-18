#include "SegmentationPlugin.h"

#include "FastForwardPlugin.h"
#include "PointsWidgetConfiguration.h"

#include "SmileInspectorCommonPlugins/BottomPanelController.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/Gui2D.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SharedTextures.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/TeethNumerationLabelsPlugin.h"
#include "SmileInspectorCommonPlugins/ToothChartPlugin.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/WebApi.h"
#include "DataModelUtils/WebServices/WebSettings.h"
#include "DataModelUtils/Workflow/WorkflowStepSegmentation.h"

#include "DataModel/JawType.h"

#include "Geometry/GeometryDataUpdater.h"

#include "Utils/ContainerUtils.h"
#include "Utils/execute.h"
#include "Utils/Reflection.h"

#include "MRIOExtras/MRCtm.h"
#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MREdgeMetric.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContourByGraphCut.h"
#include "MRMesh/MRFinally.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPointCloudRadius.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSceneColors.h"
#include "MRMesh/MRSurroundingContour.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRSymbolMesh/MRObjectLabel.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

#include "imgui.h"

constexpr auto addPointHotKey = ImGuiKey_A;

namespace
{

class SavedSelectionTeethId
{
public:
    SavedSelectionTeethId( const std::vector<SegmentationPlugin::Selection>& selections )
    {
        for ( const auto& selection : selections )
        {
            savedIds_.push_back( selection.tid );
        }
    }
    void swapSavedIds( std::vector<SegmentationPlugin::Selection>& selections )
    {
        std::vector<ToothID> selectionIds;
        auto oldSelectionsIt = savedIds_.begin();
        for ( auto& selection : selections )
        {
            selectionIds.push_back( selection.tid );
            if ( oldSelectionsIt != savedIds_.end() )
            {
                selection.tid = *( oldSelectionsIt++ );
            }
        }
        savedIds_ = std::move( selectionIds );
    }
private:
    std::vector<ToothID> savedIds_;
};

SegmentationPlugin* sInstance{ nullptr };

// Step this dialog drives; Workflow::registerDefaultSteps makes it, so it stands there from startup
Workflow::Segmentation::Step* sSegmentationStep()
{
    return dynamic_cast<Workflow::Segmentation::Step*>( Workflow::getStep( WorkflowType::Segmentation ) );
}

// The icons of the design are drawn on canvases of these sides: the one a button of the dialog carries,
// and the picture that stands beside the line saying what to do
constexpr float cButtonIconSizeUnscaled = 16.f;
constexpr float cRightViewIconSizeUnscaled = 24.f;

MR::Color sGetSegmentColor( const std::vector<std::vector<int>>& configColors, int i )
{
    static const std::vector<MR::Color> segmentationColors = [&configColors]() -> std::vector<MR::Color>
    {
        std::vector<MR::Color> colors;
        for ( const auto& configColor : configColors )
        {
            assert( configColor.size() == 3 );
            switch ( configColor.size() )
            {
            case 3:
                colors.emplace_back( configColor[0], configColor[1], configColor[2] );
                break;
            case 4:
                colors.emplace_back( configColor[0], configColor[1], configColor[2], configColor[3] );
                break;
            default:
                const std::string colorString = std::accumulate(
                    configColor.begin(), configColor.end(), std::string{},
                    []( const std::string& a, int b ) { return a + ( a.empty() ? "" : ", " ) + std::to_string( b ); } );
                Logs::error( "Wrong number of color components for segmentation: [{}]", colorString );
                break;
            }
        }
        return colors;
    }();
    return segmentationColors[i % segmentationColors.size()];
}

MR::VertId sGetClosestContourPoint( const MR::Mesh& mesh, const MR::VertId& initialPoint, const MR::EdgeLoop& contour )
{
    const auto& targetPos = mesh.points[initialPoint];
    float bestDist = std::numeric_limits<float>::max();
    MR::VertId bestVert = initialPoint;

    for ( const auto& e : contour )
    {
        MR::VertId loopVert = mesh.topology.org( e );
        const auto& loopPos = mesh.points[loopVert];
        float dist = ( loopPos - targetPos ).lengthSq();

        if ( dist < bestDist )
        {
            bestDist = dist;
            bestVert = loopVert;
        }
    }
    return bestVert;
}

std::unordered_map<int, int> sGetIndexMap( const std::vector<ToothID>& tIds )
{
    std::unordered_map<int, int> indexMap;
    for ( int i = 0; i < tIds.size(); ++i )
    {
        indexMap[tIds[i].index()] = i;
    }
    return indexMap;
}

template <typename Container>
auto sGetOrDefault( const Container& c, size_t index, const typename Container::value_type& defaultValue = {} )
{
    return index < c.size() ? c[index] : defaultValue;
}

// returns positive modulo x % y, e.g. sPositiveMod( -1, 10 ) == 9
int sPositiveMod( int x, int y )
{
    return ( x % y + y ) % y;
}

MR::Vector4f sToVector( const MR::Quaternionf& quat )
{
    return { quat.a, quat.b, quat.c, quat.d };
}

void sAppend( std::vector<MR::EdgeId>& to, const std::vector<MR::EdgeId>& with )
{
    to.insert( to.end(), with.begin(), with.end() );
}

// Change camera pos to help segment tooth
void sChangeCameraPos( MR::Viewport& viewport, const MR::Vector3f& viewPoint, const MR::Vector3f& directionToPoint )
{
    Logs::info(
        "Camera translation: {}",
        MLHelpers::JsonReflection::serializeObject( viewport.getParameters().cameraTranslation ).toStyledString() );
    Logs::info(
        "Camera trackball angle: {}",
        MLHelpers::JsonReflection::serializeObject( sToVector( viewport.getParameters().cameraTrackballAngle ) )
            .toStyledString() );
    Logs::info( "Camera view angle: {}", viewport.getParameters().cameraViewAngle );

    Logs::info( "Change camera pos" );
    viewport.setCameraTranslation( { -viewPoint.x, -viewPoint.y, -viewPoint.z } );

    MR::Quaternionf currentAngle = viewport.getParameters().cameraTrackballAngle;

    float x = MR::width( viewport.getViewportRect() ) / 2.0f;
    float y = MR::height( viewport.getViewportRect() ) / 2.0f;
    auto [_, viewDir] = viewport.unprojectPixelRay( MR::Vector2f( x, y ) );
    MR::Quaternionf newAngle = currentAngle * MR::Quaternionf( directionToPoint, viewPoint - viewDir );
    viewport.setCameraTrackballAngle( newAngle );
}

// Clears the actions of this plugin from the history. The classes it names are only declared here and
// defined at the end of the file - the casts are instantiated once the whole unit is read.
// Automatically select next jaw for segmentation. Returns JawType::Unknown in case of all jaws segmented.
JawType sGetJawTypeForNextSegmentation( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    constexpr auto requestedFirstProcessedJawType = JawType::Upper;
    auto jaws = DataModel::getJawTypes( jawPair );
    auto availableJaws = jaws;

    // The jaw the application is already on goes first while it still needs segmenting: the choice is the
    // user's, the order below only says what to offer when nothing was chosen.
    if ( const auto activeJaw = ActiveJaw::jaw(); activeJaw != JawType::Unknown &&
         std::find( jaws.begin(), jaws.end(), activeJaw ) != jaws.end() && !hasCrowns( jawPair, activeJaw ) )
    {
        return activeJaw;
    }

    jaws.erase(
        std::remove_if(
            jaws.begin(), jaws.end(), [&jawPair]( const JawType& jawType ) { return hasCrowns( jawPair, jawType ); } ),
        jaws.end() );

    // Process a situation with fully segmented case.
    if ( jaws.size() == 0 )
    {
        if ( availableJaws.size() != 1 )
        {
            Logs::info( "All jaws already segmented, display both" );
            return JawType::Unknown;
        }
        else
        {
            Logs::info( "Case has a single jaw. Display it" );
            return availableJaws[0];
        }
    }

    // Some jaws still need to be segmented
    return ( std::find( jaws.begin(), jaws.end(), requestedFirstProcessedJawType ) != jaws.end() )
        ? requestedFirstProcessedJawType
        : jaws[0];
}

} // namespace

// History of dialog: nested in plugin, so it reaches dialog state without friends
class SegmentationPlugin::ChangePickedPointsActionSegmentation : public MR::HistoryAction
{
public:
    ChangePickedPointsActionSegmentation(
        SegmentationPlugin& plugin, const std::vector<SegmentationPlugin::Selection>& selection,
        int currentSelectionIndex )
      : plugin_{ plugin }, selection_{ selection }, currentSelectionIndex_{ currentSelectionIndex } {};

    virtual std::string name() const override;
    virtual void action( Type actionType ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    SegmentationPlugin& plugin_;
    std::vector<SegmentationPlugin::Selection> selection_;
    int currentSelectionIndex_;
};

class SegmentationPlugin::SwitchJawActionSegmentation : public SegmentationPlugin::ChangePickedPointsActionSegmentation
{
public:
    SwitchJawActionSegmentation(
        SegmentationPlugin& plugin, const std::vector<SegmentationPlugin::Selection>& selection,
        int currentSelectionIndex, JawType type )
      : ChangePickedPointsActionSegmentation( plugin, selection, currentSelectionIndex ), type_( type ) {};

    virtual std::string name() const override;
    virtual void action( Type actionType ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    JawType type_;
};

class SegmentationPlugin::ResegmentJawActionSegmentation : public MR::HistoryAction
{
public:
    ResegmentJawActionSegmentation(
        SegmentationPlugin& plugin, JawType type, std::shared_ptr<DataModel::JawPair> jawPair,
        const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
        const DentalContainer<std::shared_ptr<DataModel::Crown>>& crowns, const std::shared_ptr<DataModel::Arch>& arch )
      : plugin_( plugin ), type_( type ), jawPair_( jawPair ), teeth_( teeth ), crowns_( crowns ), arch_( arch )
    {}

    virtual std::string name() const override;
    virtual void action( Type actionType ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    SegmentationPlugin& plugin_;
    JawType type_;
    std::shared_ptr<DataModel::JawPair> jawPair_;
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth_;
    DentalContainer<std::shared_ptr<DataModel::Crown>> crowns_;
    std::shared_ptr<DataModel::Arch> arch_;
};

class SegmentationPlugin::SeparateTeethActionSegmentation : public MR::HistoryAction
{
public:
    // Made before anything is cut: remembers what cutting changes besides crowns. Scan mesh is kept only
    // when @p scanMeshChanges, that is when cutting trims scan
    SeparateTeethActionSegmentation(
        SegmentationPlugin& plugin, JawType type, std::shared_ptr<DataModel::JawPair> jawPair,
        const bool scanMeshChanges );

    // Cutting turned whole pair to its axes: what is remembered of scan is turned alike, the turn itself stays
    void pairTurned( const MR::AffineXf3f& xf );

    virtual std::string name() const override;
    virtual void action( Type actionType ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    // Puts remembered state in place and remembers what was there, so undo and redo do the same
    void swapCutData_();

    SegmentationPlugin& plugin_;
    JawType type_;
    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::shared_ptr<DataModel::Crowns> crowns_;
    DataModel::ToothChart toothChart_;
    std::shared_ptr<DataModel::GingivaScan> gingivaScan_;
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> scanData_;
    std::shared_ptr<MR::Mesh> scanMesh_;
};

class SegmentationPlugin::ToothChartActionSegmentation : public MR::HistoryAction
{
public:
    ToothChartActionSegmentation(
        SegmentationPlugin& plugin, ToothID toothId, ToothChartStatus status, ToothChartStatus oldStatus )
      : plugin_( plugin ), toothId_( toothId ), status_( status ), oldStatus_( oldStatus ) {};

    virtual std::string name() const override;
    virtual void action( Type actionType ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    SegmentationPlugin& plugin_;
    ToothID toothId_;
    ToothChartStatus status_;
    ToothChartStatus oldStatus_;
};

class SegmentationPlugin::ToothChartLastSegmentActionSegmentation
  : public SegmentationPlugin::ToothChartActionSegmentation
{
public:
    ToothChartLastSegmentActionSegmentation(
        SegmentationPlugin& plugin, ToothID toothId, ToothChartStatus status, ToothChartStatus oldStatus,
        int selectionIndex, SegmentationPlugin::Selection lastSelection )
      : ToothChartActionSegmentation( plugin, toothId, status, oldStatus ), selectionIndex_( selectionIndex ),
        lastSelection_( lastSelection ) {};

    virtual std::string name() const override;
    virtual void action( Type actionType ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    int selectionIndex_;
    SegmentationPlugin::Selection lastSelection_;
};

class SegmentationPlugin::SetToothIdActionSegmentation : public MR::HistoryAction
{
public:
    SetToothIdActionSegmentation( SegmentationPlugin& plugin ) : plugin_{ plugin }, savedIds_( plugin.selections_ ) {}
    virtual std::string name() const override;
    virtual void action( Type actionType ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    SegmentationPlugin& plugin_;
    SavedSelectionTeethId savedIds_;
};

std::string SegmentationPlugin::ChangePickedPointsActionSegmentation::name() const
{
    return "Segmentation - change picked points";
}

void SegmentationPlugin::ChangePickedPointsActionSegmentation::action( Type /*actionType*/ )
{
    for ( auto& selection : plugin_.selections_ )
        selection.clear();
    std::swap( plugin_.selections_, selection_ );
    std::swap( plugin_.currentSelectionIndex_, currentSelectionIndex_ );
    plugin_.updateSelection_( plugin_.fineTuneMode_ );
    plugin_.visualizeSelection_();
}

size_t SegmentationPlugin::ChangePickedPointsActionSegmentation::heapBytes() const
{
    return 0; // this undo action will be deleted in widget disable
}

std::string SegmentationPlugin::SwitchJawActionSegmentation::name() const
{
    return "Segmentation - switch jaw";
}

void SegmentationPlugin::SwitchJawActionSegmentation::action( Type /*actionType*/ )
{
    std::swap( plugin_.jawType_, type_ );

    auto oldSelection = plugin_.selections_;
    auto oldIndex = plugin_.currentSelectionIndex_;

    plugin_.switchJaw_( plugin_.jawType_ );

    plugin_.selections_ = selection_;
    plugin_.currentSelectionIndex_ = currentSelectionIndex_;

    selection_ = std::move( oldSelection );
    currentSelectionIndex_ = oldIndex;

    plugin_.updateSelection_();
    plugin_.visualizeSelection_();
}

size_t SegmentationPlugin::SwitchJawActionSegmentation::heapBytes() const
{
    return 0; // this undo action will be deleted in widget disable
}

std::string SegmentationPlugin::ResegmentJawActionSegmentation::name() const
{
    return "Segmentation - resegment jaw";
}

void SegmentationPlugin::ResegmentJawActionSegmentation::action( Type actionType )
{
    if ( actionType == Type::Undo )
    {
        for ( const auto& crown : crowns_ )
        {
            DataModel::addCrown( jawPair_, *crown );
        }

        for ( const auto& tooth : teeth_ )
        {
            DataModel::addTooth( jawPair_, *tooth );
        }

        DataModel::addArch( jawPair_, arch_, type_ );

        plugin_.showCrowns_();
    }

    if ( actionType == Type::Redo )
    {
        plugin_.resegment_( type_ );
    }
}

size_t SegmentationPlugin::ResegmentJawActionSegmentation::heapBytes() const
{
    return 0; // this undo action will be deleted in widget disable
}

std::string SegmentationPlugin::SeparateTeethActionSegmentation::name() const
{
    return "Segmentation - separate teeth";
}

SegmentationPlugin::SeparateTeethActionSegmentation::SeparateTeethActionSegmentation(
    SegmentationPlugin& plugin, JawType type, std::shared_ptr<DataModel::JawPair> jawPair, const bool scanMeshChanges )
  : plugin_( plugin ), type_( type ), jawPair_( std::move( jawPair ) ), toothChart_( jawPair_->getToothChart() ),
    gingivaScan_( DataModel::getGingivaScan( jawPair_, type_ ) )
{
    if ( const auto jawScan = DataModel::getJawScan( jawPair_, type_ ) )
    {
        scanData_ = jawScan->cloneDentalData();
        if ( scanMeshChanges && jawScan->meshPtr() )
            scanMesh_ = std::make_shared<MR::Mesh>( *jawScan->meshPtr() );
    }
}

void SegmentationPlugin::SeparateTeethActionSegmentation::pairTurned( const MR::AffineXf3f& xf )
{
    if ( scanMesh_ )
        scanMesh_->transform( xf );
    if ( const auto data = std::dynamic_pointer_cast<DataModel::JawScan::DentalData>( scanData_ ) )
    {
        for ( auto& [points, toothId] : data->teethAreaPoints )
        {
            for ( MR::Vector3f& point : points )
                point = xf( point );
        }
    }
}

void SegmentationPlugin::SeparateTeethActionSegmentation::swapCutData_()
{
    auto& toothChart = jawPair_->getToothChartRef();
    DataModel::ToothChart toothChartNow = toothChart;
    toothChart = toothChart_;
    toothChart_ = std::move( toothChartNow );

    const auto gingivaScanNow = DataModel::getGingivaScan( jawPair_, type_ );
    if ( gingivaScan_ )
        DataModel::addGingivaScan( jawPair_, type_, gingivaScan_ );
    else
        DataModel::removeGingivaScan( jawPair_, type_ );
    gingivaScan_ = gingivaScanNow;

    if ( const auto jawScan = DataModel::getJawScan( jawPair_, type_ ) )
    {
        if ( scanMesh_ )
            scanMesh_ = jawScan->updateMesh( scanMesh_ );
        if ( scanData_ )
            jawScan->swapDentalData( scanData_ );
    }
}

void SegmentationPlugin::SeparateTeethActionSegmentation::action( Type actionType )
{
    if ( actionType == Type::Undo )
    {
        crowns_ = DataModel::getCrownsTree( jawPair_, type_ );
        crowns_->detachFromParent();
        swapCutData_();
        if ( plugin_.isActive() )
        {
            plugin_.switchJaw_( type_ );
        }
    }

    if ( actionType == Type::Redo )
    {
        auto jaw = getJaw( jawPair_, type_ );
        jaw->addChild( crowns_ );
        swapCutData_();

        if ( plugin_.isActive() )
        {
            if ( type_ == JawType::Upper )
                plugin_.switchJaw_( JawType::Lower );
        }
    }
}

size_t SegmentationPlugin::SeparateTeethActionSegmentation::heapBytes() const
{
    return sizeof( *this ) + ( scanMesh_ ? scanMesh_->heapBytes() : 0 );
}

std::string SegmentationPlugin::ToothChartActionSegmentation::name() const
{
    return "Segmentation - tooth chart change";
}

void SegmentationPlugin::ToothChartActionSegmentation::action( Type actionType )
{
    if ( actionType == Type::Undo )
    {
        plugin_.jawPair_->getToothChartRef().setStatus( toothId_, oldStatus_ );
    }

    if ( actionType == Type::Redo )
    {
        plugin_.jawPair_->getToothChartRef().setStatus( toothId_, status_ );
    }

    if ( toothId_.jawType() == plugin_.jawType_ &&
         plugin_.pickPointManager_->getSurfaceContour( plugin_.jawScan_ ).size() > 1 )
        plugin_.checkAndEnumerateTeeth_();
}

size_t SegmentationPlugin::ToothChartActionSegmentation::heapBytes() const
{
    return 0;
}

std::string SegmentationPlugin::ToothChartLastSegmentActionSegmentation::name() const
{
    return "Segmentation - tooth chart change with selection";
}

void SegmentationPlugin::ToothChartLastSegmentActionSegmentation::action( Type actionType )
{
    if ( actionType == Type::Undo )
    {
        plugin_.selections_.push_back( lastSelection_ );
        std::swap( plugin_.currentSelectionIndex_, selectionIndex_ );
    }

    if ( actionType == Type::Redo )
    {
        plugin_.selections_.pop_back();
        std::swap( plugin_.currentSelectionIndex_, selectionIndex_ );
    }

    plugin_.updateSelection_();
    plugin_.visualizeSelection_();
    plugin_.removeLabels_();

    SegmentationPlugin::ToothChartActionSegmentation::action( actionType );
}

size_t SegmentationPlugin::ToothChartLastSegmentActionSegmentation::heapBytes() const
{
    return 0;
}

std::string SegmentationPlugin::SetToothIdActionSegmentation::name() const
{
    return "Segmentation - tooth id change for selection";
}

void SegmentationPlugin::SetToothIdActionSegmentation::action( Type actionType )
{
    if ( actionType == Type::Undo || actionType == Type::Redo )
    {
        savedIds_.swapSavedIds( plugin_.selections_ );
    }
    plugin_.checkAndEnumerateTeeth_();
}

size_t SegmentationPlugin::SetToothIdActionSegmentation::heapBytes() const
{
    return 0;
}

void SegmentationPlugin::clearSegmentationHistory_()
{
    MR::FilterHistoryByCondition(
        []( const std::shared_ptr<MR::HistoryAction>& action )
        {
            return bool( std::dynamic_pointer_cast<ChangePickedPointsActionSegmentation>( action ) ) ||
                bool( std::dynamic_pointer_cast<SeparateTeethActionSegmentation>( action ) ) ||
                bool( std::dynamic_pointer_cast<ToothChartActionSegmentation>( action ) ) ||
                bool( std::dynamic_pointer_cast<ResegmentJawActionSegmentation>( action ) ) ||
                bool( std::dynamic_pointer_cast<SetToothIdActionSegmentation>( action ) );
        } );
}

struct SegmentationDialogStyle : public BaseDialogStyle
{
    SegmentationDialogStyle()
    {
        crossIconSizeUnscaled_ =
            MLHelpers::getConfig<float, "technical.SegmentationPlugin.DialogStyle.crossIconSize">();
        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Separate individual teeth.<br><b>How:</b><br>"
                "<tab>1. Click <b>AI Segmentation</b>, or<br>"
                "<tab>2. Manually place buccal and lingual points per tooth.<br>"
                "<tab>3. You can edit or delete individual segments.<br>" );
    }

    // The side the cross of a segment is drawn at, over the scene rather than in the dialog
    float crossIconSize() const { return scaleScreenPoint( crossIconSizeUnscaled_ ); }
    std::shared_ptr<MR::ImGuiImage> crossSign() const
    {
        return HelpersUI::getCrossTexture( { crossIconSize(), crossIconSize() } );
    }
private:
    float crossIconSizeUnscaled_ = 0.f;
};

void SegmentationPlugin::Selection::clearPath()
{
    if ( objPath )
    {
        objPath->removeAllChildren();
        objPath->detachFromParent();
    }
    objPath.reset();
}

void SegmentationPlugin::Selection::clearPickpointManager()
{
    if ( pickPointManager )
    {
        pickPointManager->clear();
        pickPointManager->disconnect();
        pickPointManager.reset();
    }
}

SegmentationPlugin::SegmentationPlugin()
  : PluginParent( "Segmentation", WorkflowType::Segmentation, MR::StatePluginTabs::Other, "workflow_segmentation" )
{
    sInstance = this;
}

SegmentationPlugin::~SegmentationPlugin() noexcept
{
    sInstance = nullptr;

    aiTaskExecutor_.cancel();
    aiTaskExecutor_.wait();
}

SegmentationPlugin* SegmentationPlugin::instance()
{
    return sInstance;
}

std::string SegmentationPlugin::disableReason_() const
{
    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted && !isFastForwardInProgress() )
        return checkScansFacialOcclusalAdjusted.error();
    return {};
}

void SegmentationPlugin::adjustSelectedContour_()
{
    auto& selectedContour = selections_[currentSelectionIndex_];

    const auto contourBoundaryes = MR::findLeftBoundary( jawScan_->meshPtr()->topology, selectedContour.markedBitSet );

    if ( contourBoundaryes.size() == 0 )
    {
        Logs::warn( "Trying to adjust empty contour. Index:{}", currentSelectionIndex_ );
        MR::pushNotification(
            { .text = s_tr( "Trying to adjust empty contour." ), .type = MR::NotificationType::Warning } );
        return;
    }

    MR::AppendHistory<ChangePickedPointsActionSegmentation>( *this, selections_, currentSelectionIndex_ );

    auto& contourBoundary = contourBoundaryes[0];
    size_t numberOfPointsForAdjust = params_.adjustContourPointsCount;

    if ( contourBoundary.size() < numberOfPointsForAdjust )
        numberOfPointsForAdjust = contourBoundary.size();

    auto step = contourBoundary.size() / numberOfPointsForAdjust;

    selectedContour.pickedPoints.clear();
    selectedContour.isOrderedCountour = true;
    const auto& mesh = *jawScan_->meshPtr();
    for ( int i = 0; i < numberOfPointsForAdjust; ++i )
    {
        MR::EdgeId edgeId = contourBoundary[step * i];
        auto v = mesh.topology.org( edgeId );
        Logs::info( "Adjust contour new vert: {}", (int)v );
        selectedContour.pickedPoints.push_back( mesh.toTriPoint( v ) );
    }
    updateSelection_();
    visualizeSelection_();
    updatePathPolyline_( true );
}

void SegmentationPlugin::adjustAllContours_()
{
    if ( !fineTuneMode_ || selections_.empty() )
        return;

    for ( auto& contour : selections_ )
    {
        size_t numberOfPointsForAdjust = params_.adjustContourPointsCount;

        if ( contour.pickedPoints.size() < numberOfPointsForAdjust )
        {
            const auto contourBoundaries = MR::findLeftBoundary( jawScan_->meshPtr()->topology, contour.markedBitSet );

            if ( contourBoundaries.size() == 0 )
            {
                Logs::warn( "Trying to adjust empty contour. Index:{}", toString( contour.tid ) );
                continue;
            }
            auto& contourBoundary = contourBoundaries[0];
            if ( contourBoundary.size() < numberOfPointsForAdjust )
                numberOfPointsForAdjust = contourBoundary.size();

            auto step = contourBoundary.size() / numberOfPointsForAdjust;
            contour.pickedPoints.clear();
            contour.isOrderedCountour = true;
            const auto& mesh = *jawScan_->meshPtr();
            for ( int i = 0; i < numberOfPointsForAdjust; ++i )
            {
                MR::EdgeId edgeId = contourBoundary[step * i];
                auto v = mesh.topology.org( edgeId );
                Logs::info( "Adjust contour {} new vert: {}", toString( contour.tid ), (int)v );
                contour.pickedPoints.push_back( mesh.toTriPoint( v ) );
            }
        }
    }
    updateSelection_();
    visualizeSelection_();
}

std::optional<JawType> SegmentationPlugin::jawPreferred_() const
{
    // Asked just before the plugin goes on, while it still has no pair of its own: the only place the
    // active one is taken directly, and the very pair loadJawPair_ is about to keep.
    const auto jawType = sGetJawTypeForNextSegmentation( DataModel::getActiveJawPair() );
    // Everything is segmented already: no jaw of its own to ask for
    if ( jawType == JawType::Unknown )
        return std::nullopt;
    return jawType;
}

void SegmentationPlugin::connectDataOnEnable_()
{
    // The jaw comes from here whoever chose it - the buttons of the dialog, the button of the panel or
    // another plugin. The plugin's own switches report themselves and are heard back as a no-op.
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() != Event::Type::JawTypeSelected )
                return;
            const auto eventData = reinterpret_cast<EventDataJawTypeSelected*>( event.data() );
            goToJaw_( eventData->jawType );
        } );
}

void SegmentationPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool SegmentationPlugin::hasUnappliedSegmentation_() const
{
    // Segments enough to become crowns are committed instead of lost, and a segmented jaw has nothing left
    if ( segmentsReady_ || isSegmentedAndHasCrown_( jawType_ ) )
        return false;

    return std::any_of(
        selections_.begin(), selections_.end(),
        []( const Selection& selection ) { return !selection.pickedPoints.empty() || selection.markedBitSet.any(); } );
}

void SegmentationPlugin::goToJaw_( const JawType jawType )
{
    if ( jawType == JawType::Unknown || jawType == jawType_ || !DataModel::getJaw( jawPair_, jawType ) )
        return;

    auto go = [this, jawType]
    {
        // Apply changes in case of jaw has numered segments and not hasCrowns yet
        if ( segmentsReady_ && !isSegmentedAndHasCrown_( jawType_ ) )
            getAssignCallback_()();

        removeLabels_();
        switchJaw_( jawType );
        if ( isSegmentedAndHasCrown_( jawType ) )
            showSegmentedJaw_();
    };

    if ( !hasUnappliedSegmentation_() )
    {
        go();
        return;
    }

    // The choice has already moved on, so a refusal has to bring it back
    const JawType jawLeft = jawType_;
    HelpersUI::ImGuiShowModalDialog( {
        .dialogType = HelpersUI::ModalDialogType::YesNo,
        .name = s_tr( "Switch Jaw" ),
        .texts =
            { s_tr( "The teeth marked on this jaw are not ready to be applied and will be lost." ),
              s_tr( "Switch the jaw anyway?" ) },
        .okYesCallback = go,
        .noCallback = [jawLeft] { ActiveJaw::set( jawLeft ); },
        .cancelCallback = [jawLeft] { ActiveJaw::set( jawLeft ); },
    } );
}

bool SegmentationPlugin::drawCautionDialog_()
{
    if ( !cautionDialogOpened_ )
        return false;

    const std::string pluginName = HelpersUI::getPluginRibbonName( this );
    const auto continueShow = HelpersUI::ImGuiDrawModalDialog( {
        .dialogType = HelpersUI::ModalDialogType::YesNo,
        .name = pluginName + s_tr( " Warning!" ),
        .texts =
            { { s_tr(
                  "This action completelly removes previous segmentaion, gingiva, matched crowns, teeth and the final position for the given jaw." ) },
              { s_tr( "Resegment anyway ?" ) } },
    } );

    if ( !continueShow )
    {
        cautionDialogOpened_ = false;
        if ( continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonPressedYesOk )
            return true;
    }
    return false;
}

void SegmentationPlugin::startAiSegmentation_()
{
    static auto onError = []( const std::string& msg )
    {
        HelpersUI::ImGuiShowModalDialog( {
            .dialogType = HelpersUI::ModalDialogType::Error,
            .name = s_tr( "AI Segmentation" ),
            .texts = { msg },
        } );
    };

    const auto disableReason = disableAISegmentationReason_();
    if ( !disableReason.empty() )
    {
        Logs::error( "{}", disableReason );
        onError( disableReason );
        return;
    }

    if ( !jawScan_ )
    {
        Logs::error( "Failed to start AI segmentation without jaw scan." );
        return;
    }

    // drop scans selection
    if ( jawScan_->isSelected() )
        jawScan_->select( false );

    // guard from call task twice when fast forwarding
    auto progressHolder = startProgressHolding_();

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Segmentation" ),
        [this, progressHolder, webJobsParams = makeWebJobsParams_(),
         workflowParams = makeWorkflowSegmentationParams_()]()
        {
            MR::ProgressBar::nextTask( _tr( "Segmentation" ) );

            // dev menu may pick another service or model, so parameters are this dialog's
            auto request = Workflow::Segmentation::makeRequest( DataModel::Case::instance(), true );
            request.webJobsParams = webJobsParams;
            request.workflowParams = workflowParams;

            const auto result = Workflow::Segmentation::runAiSegmentation(
                jawPair_, jawType_, request, []( const std::string& stage )
                { MR::ProgressBar::forceSetTaskName( s_tr( stage ) ); }, MR::ProgressBar::callBackSetProgress );
            if ( !result.error.empty() )
                Logs::error( "AI Segmentation error: {}", result.error );

            return [this, progressHolder, result]()
            {
                aiServiceDev_.lastDebugArtifactsFolder = result.debugArtifactsFolder;

                if ( result.canceled )
                {
                    cancelProgress_();
                    onError( s_tr( MR::stringOperationCanceled() ) );
                    return;
                }

                if ( !result.error.empty() )
                {
                    failProgress_( result.error );
                    onError( s_tr( result.error ) );
                    return;
                }

                if ( result.segments )
                {
                    toothOrder_.clear();
                    mappedSelections_.clear();
                    mappedBitSets_.clear();
                    selections_.clear();
                    Logs::info(
                        "Jaw : {}",
                        DataModel::getJawScan( jawPair_, jawType_ )->meshPtr()->topology.getValidFaces().count() );

                    for ( const auto& tooth :
                          Workflow::Segmentation::acceptAiSegments( jawPair_, jawType_, *result.segments ) )
                        selections_.push_back(
                            Selection{ .markedBitSet = *tooth, .tid = tooth.id(), .aiSegmented_ = true } );
                    currentSelectionIndex_ = -1;
                    handlePickPoint_ = true;
                    updateSelection_();
                    if ( jawType_ == JawType::Upper )
                    {
                        const auto& camera = CameraUtils::CameraDirection::getBottomView();
                        CameraUtils::setCamera(
                            viewer->viewport().id, camera.dir, camera.up, params_.finalCameraFitDataScale );
                    }
                    else
                    {
                        const auto& camera = CameraUtils::CameraDirection::getTopView();
                        CameraUtils::setCamera(
                            viewer->viewport().id, camera.dir, camera.up, params_.finalCameraFitDataScale );
                    }
                    visualizeSelection_();
                    checkAndEnumerateTeeth_();
                    if ( isFullySegmented_() && ( fineTuneMode_ || params_.fineTuneModeAfterAISegmentation ) )
                    {
                        setFineTuneMode_( true );
                    }
                }
            };
        },
        1 );
}

WebServices::WebJobsParams SegmentationPlugin::makeWebJobsParams_() const
{
    auto params = WebServices::getWebJobsParams();
    if ( !aiServiceDev_.initialized )
        return params;
    params.segmentationApi = aiServiceDev_.serviceIdx == 1 ? WebServices::SegmentationApiType::workflowJobs
                                                           : WebServices::SegmentationApiType::jobs;
    return params;
}

WebServices::WorkflowSegmentationParams SegmentationPlugin::makeWorkflowSegmentationParams_() const
{
    auto params = WebServices::getWorkflowSegmentationParams();
    if ( !aiServiceDev_.initialized )
        return params;
    params.method = aiServiceDev_.methodIdx == 1 ? WebServices::SegmentationMethod::cylindrical
                                                 : WebServices::SegmentationMethod::occlusal;
    params.occlusalModelId = aiServiceDev_.occlusalModelId;
    params.cylindricalModelId = aiServiceDev_.cylindricalModelId;
    params.downloadDebugArtifacts = aiServiceDev_.downloadDebugArtifacts;
    return params;
}

void SegmentationPlugin::loadWorkflowModels_()
{
    aiServiceDev_.modelsLoading = true;
    aiServiceDev_.modelsStatus.clear();
    aiTaskExecutor_.run(
        [this]()
        {
            auto res = WebServices::SegmentationApiWorkflow::listModels();
            MR::CommandLoop::appendCommand(
                [this, res]()
                {
                    auto& dev = aiServiceDev_;
                    if ( res )
                    {
                        dev.models = res.value();
                        dev.modelsStatus = fmt::format( "{} models available", dev.models.size() );

                        auto validateModel = [&dev]( const std::string& id, const std::string& type )
                        {
                            if ( id.empty() )
                                return;
                            const bool found = std::any_of(
                                dev.models.begin(), dev.models.end(),
                                [&]( const WebServices::SegmentationApiWorkflow::ModelInfo& m )
                                { return m.id == id && m.type == type; } );
                            if ( !found )
                                Logs::error(
                                    "Segmentation model '{}' (type '{}') is not available in the workflow service", id,
                                    type );
                        };
                        validateModel( dev.occlusalModelId, "occlusal" );
                        validateModel( dev.cylindricalModelId, "cylindrical" );
                    }
                    else
                    {
                        dev.modelsStatus = res.error();
                        Logs::error( "Failed to list segmentation models: {}", res.error() );
                    }
                    dev.modelsLoading = false;
                } );
        } );
}

void SegmentationPlugin::drawAiServiceDevUi_()
{
    auto& dev = aiServiceDev_;

    MR::UI::separator();
    static const std::vector<std::string> serviceNames = { "jobs (legacy)", "workflowJobs (new)" };
    SI::UI::combo( _tr( "AI segmentation service" ), &dev.serviceIdx, serviceNames );
    if ( dev.serviceIdx != 1 )
        return;

    MR::UI::transparentTextWrapped( "%s", _tr( "Segmentation method" ) );
    SI::UI::radioButton( _tr( "occlusal" ), &dev.methodIdx, 0 );
    ImGui::SameLine();
    SI::UI::radioButton( _tr( "cylindrical" ), &dev.methodIdx, 1 );

    if ( dev.models.empty() && !dev.modelsLoading && dev.modelsStatus.empty() )
        loadWorkflowModels_();

    SI::UI::checkbox( _tr( "Download debug artifacts (ply, json)" ), &dev.downloadDebugArtifacts );

    if ( dev.downloadDebugArtifacts && !dev.lastDebugArtifactsFolder.empty() )
    {
        std::error_code ec;
        if ( std::filesystem::exists( dev.lastDebugArtifactsFolder, ec ) )
        {
            const std::string openLabel = s_tr( "Open debug artifacts folder" ) + "##SegmentationPlugin";
            const std::string openTooltip = PathUtils::pathToString( dev.lastDebugArtifactsFolder );
            if ( SI::UI::button( SI::UI::ButtonType::Standard, openLabel.c_str(), {}, openTooltip.c_str() ) )
                Platform::openFolderInFileExplorer( dev.lastDebugArtifactsFolder );
        }
    }

    {
        const std::string loadLabel = s_tr( "Reload models" ) + "##SegmentationPlugin";
        const std::string loadTooltip = s_tr( "Fetch the available model list from the segmentation service." );
        const std::string loadDisableReason = s_tr( "Loading models..." );
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, loadLabel.c_str(), {}, loadTooltip.c_str(),
                 dev.modelsLoading ? loadDisableReason.c_str() : nullptr ) )
        {
            loadWorkflowModels_();
        }
        if ( !dev.modelsStatus.empty() )
            MR::UI::transparentTextWrapped( "%s", dev.modelsStatus.c_str() );
    }

    auto drawModelCombo = [&dev]( const char* label, const std::string& modelType, std::string& selectedId )
    {
        std::vector<std::string> names = { "<service default>" };
        std::vector<std::string> ids = { std::string{} };
        int idx = 0;
        for ( const auto& model : dev.models )
        {
            if ( model.type != modelType )
                continue;
            names.push_back(
                fmt::format(
                    "{}{}{}", model.id, model.isDefault ? " (default)" : "",
                    model.deprecated ? " (deprecated)" : "" ) );
            ids.push_back( model.id );
            if ( model.id == selectedId )
                idx = int( ids.size() ) - 1;
        }
        if ( !selectedId.empty() && idx == 0 )
        {
            names.push_back( fmt::format( "{} (not in the list)", selectedId ) );
            ids.push_back( selectedId );
            idx = int( ids.size() ) - 1;
        }
        if ( SI::UI::combo( label, &idx, names ) )
            selectedId = ids[idx];
    };
    drawModelCombo( _tr( "Occlusal model" ), "occlusal", dev.occlusalModelId );
    drawModelCombo( _tr( "Cylindrical model" ), "cylindrical", dev.cylindricalModelId );
}

void SegmentationPlugin::drawGui2D_DeleteButtons_()
{
    if ( !jawScan_ )
        return;
    if ( fineTuneMode_ )
        return;

    if ( isSegmentedAndHasCrown_( jawType_ ) )
        return;

    const auto& mesh = *jawScan_->meshPtr();
    auto jawScanBBoxCenter = mesh.computeBoundingBox().center();
    const auto jaw = DataModel::getJaw( jawPair_, jawType_ );

    const DentalBitset avaliableIds = getAvaliableIdsForSelection_();
    DentalBitset freeToothIds = avaliableIds;
    for ( int i = 0; i < selections_.size(); i++ )
    {
        // Do not preview remove mark for noncomplite contour;
        if ( !selections_[i].aiSegmented_ && selections_[i].pickedPoints.size() <= 1 )
            continue;

        ImVec2 position;
        if ( segmentationDeleteMarkPositionType_ == SegmentationDeleteMarkPositionType::Boundin_Box_Corner )
        {
            /////// b-box corner
            const auto& boundingBox = mesh.computeBoundingBox( &selections_[i].markedBitSet );
            position =
                HelpersUI::Gui2D::get2DBoundingBoxInScreenCoords( viewer->viewport(), boundingBox ).getBottomRight();
        }
        if ( segmentationDeleteMarkPositionType_ == SegmentationDeleteMarkPositionType::Bounding_Box_Center )
        {
            ///// B-box center
            const auto& boundingBox = mesh.computeBoundingBox( &selections_[i].markedBitSet );
            position = transformToScreenCoords( viewer->viewport(), boundingBox.center() );
        }
        if ( segmentationDeleteMarkPositionType_ == SegmentationDeleteMarkPositionType::All_Verts_Projection_To_Screen )
        {
            ////// Teeth bitset's
            auto markedVertBitSet = MR::getIncidentVerts( mesh.topology, selections_[i].markedBitSet );
            position = HelpersUI::Gui2D::get2DBoundingBoxInScreenCoords( viewer->viewport(), mesh, markedVertBitSet )
                           .getBottomRight();
        }
        if ( segmentationDeleteMarkPositionType_ == SegmentationDeleteMarkPositionType::Occlusial_Top_Point )
        {
            auto upDirection = ( jawScan_->getJawType() == JawType::Lower )
                ? *jawPair_->getGlobalOcclusalDirection()
                : -( *jawPair_->getGlobalOcclusalDirection() );

            auto v = MR::findDirMax( upDirection, MR::MeshPart( mesh, &selections_[i].markedBitSet ) );
            position = transformToScreenCoords( viewer->viewport(), jaw->worldXf()( mesh.points[v] ) );
        }
        if ( segmentationDeleteMarkPositionType_ == SegmentationDeleteMarkPositionType::Ray_From_Center )
        {
            const auto& boundingBoxCenter = mesh.computeBoundingBox( &selections_[i].markedBitSet ).center();
            auto position3D = boundingBoxCenter +
                ( boundingBoxCenter - jawScanBBoxCenter ).normalized() * distanceForRayFromCenterDEBUG_;
            position = transformToScreenCoords( viewer->viewport(), jaw->worldXf()( position3D ) );
        }

        // Logs::info( "draw delete button i:{} x:{} y:{}", i, position.x, position.y );
        ImVec2 imageSize( style()->crossIconSize(), style()->crossIconSize() );

        HelpersUI::Gui2D::ImageButtonParams imageButtonParams;
        imageButtonParams.textureId = style()->crossSign()->getImTextureId();
        imageButtonParams.imageSize = imageSize;
        if ( HelpersUI::Gui2D::drawImageButton( position, imageButtonParams ) )
        {
            deleteContour_( i );
        }
    }
}

void SegmentationPlugin::deleteContour_( const int index )
{
    MR::AppendHistory<ChangePickedPointsActionSegmentation>( *this, selections_, index );
    if ( index < selections_.size() )
    {
        if ( fineTuneMode_ )
        {
            setFineTuneMode_( false );
        }
        selections_.erase( selections_.begin() + index );

        // TODO compare index with currentSelectionIndex_;
        if ( currentSelectionIndex_ > 0 )
            --currentSelectionIndex_;
        removeLabels_();
        clearPath_();
        updateSelection_();
        visualizeSelection_();
        checkAndEnumerateTeeth_();
    }
}

void SegmentationPlugin::setFineTuneMode_( bool mode )
{
    fineTuneMode_ = mode;
    if ( fineTuneMode_ )
    {
        // remove
        pickPointManager_.reset();
        clearPath_();
        adjustAllContours_();
        for ( auto& contour : selections_ )
        {
            contour.aiSegmented_ = false;
        }
    }
    else
    {
        for ( auto& selection : selections_ )
        {
            selection.clear();
        }
        enablePicking_();
        // SI-1068 - need to re-set selection after quiting from FineTune mode
        updateSelection_();
        visualizeSelection_();
        handlePickPoint_ = true;
        handleSegmentModeOn_ = true;
    }
}

std::string SegmentationPlugin::disableAISegmentationReason_()
{
    if ( isSegmentedAndHasCrown_( jawType_ ) )
        return _tr( "Scan is already segmented." );

    return permissionDisabledReason();
}

void SegmentationPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    if ( !ImGui::BeginTable( "Info table###SegmentationPlugin", 2 ) )
        return;

    // What to hold and what to click: the key in a frame of the design's own size, then the mouse button
    // beside it. The columns are what keep the keys of the rows under one another.
    const float innerSpacing = ImGui::GetStyle().ItemInnerSpacing.x;

    auto drawHint = [&]( const std::string& text, const std::string& key )
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", text.c_str() );

        ImGui::TableSetColumnIndex( 1 );
        SI::UI::hintKey( key );
        ImGui::SameLine( 0.f, innerSpacing );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "+" );
        ImGui::SameLine( 0.f, innerSpacing );
        SI::UI::icon( SI::UI::cMouseLeftIcon );
    };

    drawHint( s_tr( "Add point:" ), "A" );
    drawHint( s_tr( "Delete point:" ), PlatformUI::getAltButtonName() );
    ImGui::EndTable();
}

void SegmentationPlugin::drawSimpleContent_( ImGuiContext* ctx, const bool withHints )
{
    // Any jaw of the case may be taken at any time - the switch itself asks about the work it would lose.
    // Under the tabs, as in every dialog of them
    drawActiveJawHeader_();

    {
        const auto disableReason = disableAISegmentationReason_();
        const std::string aiButtonTooltip = s_tr( "Automatically segment teeth using AI." );

        const float iconSide = scaleScreenPoint( cButtonIconSizeUnscaled );
        const MR::Vector2f buttonSize = { ImGuiHelpers::calcItemWidth( 1 ), style()->buttonHeight() };
        if ( SI::UI::buttonIconicSvg(
                 SI::UI::ButtonType::Main, SI::UI::cAiStarsIcon, { iconSide, iconSide },
                 _tr( "AI Segmentation[permission_allow_ai_segmentation]" ), buttonSize, aiButtonTooltip.c_str(),
                 disableReason.c_str() ) )
        {
            Logs::info( "AI Segmentation -- pressed" );
            startAiSegmentation_();
        }
    }

    const MR::Vector2f buttonSize = { ImGuiHelpers::calcItemWidth( 2 ), style()->buttonHeight() };

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        // delete
        const bool deleteContourAvailable = jawScan_ && ( currentSelectionIndex_ < selections_.size() );
        const std::string deleteButtonDisableReason = s_tr( "No selected contour." );
        const char* disableReason = deleteContourAvailable ? nullptr : deleteButtonDisableReason.c_str();
        const std::string deleteButtonTooltip = s_tr( "Delete one (selected) tooth contour and points for them." );
        const auto deleteLabel = s_tr( "Delete" ) + "##SegmentationPlugin";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, deleteLabel.c_str(), buttonSize, deleteButtonTooltip.c_str(),
                 disableReason ) )
        {
            deleteContour_( currentSelectionIndex_ );
        }
    }

    // The two actions share the row: halves when both captions fit, else each keeps the width of its own
    const std::string modeButtonLabel =
        fineTuneMode_ ? s_tr( "Segmentation" ) + "##SegmentationPlugin" : s_tr( "Fine Tune" ) + "##SegmentationPlugin";
    const auto resetLabel = s_tr( "Reset" ) + "##SegmentationPlugin";
    const float iconSide = scaleScreenPoint( cButtonIconSizeUnscaled );
    // The first one carries an icon before its caption, the second nothing
    const auto columnWidths = ImGuiHelpers::calcButtonColumnWidths(
        { modeButtonLabel, resetLabel }, { iconSide + ImGui::GetStyle().ItemInnerSpacing.x, 0.f } );
    const bool actionsTable =
        ImGui::BeginTable( "##SegmentationActions", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX );
    if ( actionsTable )
    {
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[0] );
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[1] );
        ImGui::TableNextColumn();
    }

    { // adjust
        const bool changeModeAvailable = fineTuneMode_ || ( jawScan_ && !selections_.empty() );
        const std::string adjustButtonDisableReason = s_tr( "No selected contour." );
        const char* disableReason = changeModeAvailable ? nullptr : adjustButtonDisableReason.c_str();
        const std::string adjustButtonTooltip = s_tr( "Adds set of additional points for contour fine tuning." );

        const MR::Vector2f modeButtonSize = { ImGui::GetContentRegionAvail().x, style()->buttonHeight() };
        if ( SI::UI::buttonIconicSvg(
                 SI::UI::ButtonType::Secondary, SI::UI::cFineTuneIcon, { iconSide, iconSide }, modeButtonLabel.c_str(),
                 modeButtonSize, adjustButtonTooltip.c_str(), disableReason ) )
        {
            setFineTuneMode_( !fineTuneMode_ );
        }
    }

    if ( actionsTable )
        ImGui::TableNextColumn();

    { // reset
        bool resetAvailable = ( jawType_ != JawType::Unknown ) &&
            ( isSegmentedAndHasCrown_( jawType_ ) ||
              ( jawScan_ &&
                ( ( selections_.size() > 0 ) ||
                  ( pickPointManager_ && pickPointManager_->getSurfaceContour( jawScan_ ).size() ) ) ) );

        const std::string resetButtonDisableReason = s_tr( "No selected contour or points." );
        const char* disableReason = resetAvailable ? nullptr : resetButtonDisableReason.c_str();
        const std::string resetButtonTooltip = s_tr( "Clear all current segmentation for the selected jaw." );
        const MR::Vector2f resetButtonSize = { ImGui::GetContentRegionAvail().x, style()->buttonHeight() };
        if ( SI::UI::button(
                 SI::UI::ButtonType::Destructive, resetLabel.c_str(), resetButtonSize, resetButtonTooltip.c_str(),
                 disableReason ) )
        {
            if ( isSegmentedAndHasCrown_( jawType_ ) )
            {
                cautionDialogOpened_ = true;
                jawToResegment_ = jawType_;
            }
            else
            {
                MR::AppendHistory<ChangePickedPointsActionSegmentation>( *this, selections_, currentSelectionIndex_ );
                if ( fineTuneMode_ )
                    setFineTuneMode_( false );
                jawScan_->clearTeethAreaPoints();
                switchJaw_( jawType_ );
            }
        }
    }

    if ( actionsTable )
        ImGui::EndTable();

    if ( withHints && !fineTuneMode_ )
        drawInfoPanel_( ctx );
}

void SegmentationPlugin::drawAdvancedContent_()
{
    drawActiveJawHeader_();

    { // what to do, beside the picture of it
        const float side = scaleScreenPoint( cRightViewIconSizeUnscaled );
        const ImVec2 iconSize{ std::round( side ), std::round( side ) };
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        // The drawing is the design's own, red mark and all, so it is taken as it is and not repainted
        if ( const auto icon = ImGuiHelpers::loadIconSVG( SI::UI::cRightViewIcon, iconSize ) )
            ImGui::GetWindowDrawList()->AddImage(
                icon->getId(), pos, { pos.x + iconSize.x, pos.y + iconSize.y }, { 0.f, 1.f }, { 1.f, 0.f } );
        ImGui::Dummy( iconSize );
        ImGui::SameLine( 0.f, ImGui::GetStyle().ItemInnerSpacing.x );

        // Two items rather than one text of two lines: the lines of one stand as close as the font puts
        // them, and the design leaves more room. A group keeps the second beside the picture, not under it.
        HelpersUI::WithStyle instructionStyle( SI::UI::cDialogInstructionStyle );
        ImGui::BeginGroup();
        ImGui::TextWrapped( "%s", _tr( "Start segmenting teeth by clicking on margin line." ) );
        ImGui::TextWrapped( "%s", _tr( "One point at buccal and one at lingual side, per each tooth." ) );
        ImGui::EndGroup();
    }

    // What the dialog says stands apart from what it asks: two spacings, as the design sets a block off
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + ImGui::GetStyle().ItemSpacing.y );

    SI::UI::checkbox( _tr( "Fine Tune after AI segmentation" ), &params_.fineTuneModeAfterAISegmentation );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Enable manual editing after AI finishes segmentation." ) );

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        ImGui::NewLine();
        SI::UI::checkbox(
            _tr( "Allow Disabled Teeth For Manual Numeration" ), &params_.allowDisabledTeethForManualNumeration );
        SI::UI::comboByEnum( _tr( "Delete mark position" ), &segmentationDeleteMarkPositionType_ );
        SI::UI::slider( _tr( "Distance ForRayFromCenterDEBUG" ), distanceForRayFromCenterDEBUG_, 0.0f, 20.0f );

        const std::string acceptButtonTooltip = s_tr( "Accepts current jaw crowns segmentation." );
        const std::string acceptButtonDisableReason =
            segmentsReady_ ? std::string{} : s_tr( "Scans have not yet been segmented." );
        const auto acceptLabel = s_tr( "Accept" ) + "##SegmentationPlugin";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, acceptLabel.c_str(), {}, acceptButtonTooltip.c_str(),
                 acceptButtonDisableReason.empty() ? nullptr : acceptButtonDisableReason.c_str() ) )
        {
            getAssignCallback_()();
        }

        SI::UI::checkbox(
            _tr( "Block pick if segments more then allowed teeth" ), &params_.blockPickIfAllAllowedSegmentsDone );

        SI::UI::checkbox( _tr( "Perform autocleanup jawScan after segmentation" ), &params_.jawScanAutoCleanup );

        if ( SI::UI::checkbox( _tr( "Enumerate non full arch" ), &params_.allowManualTeethNumerationForNonFullArch ) )
        {
            checkAndEnumerateTeeth_();
        }

        drawAiServiceDevUi_();
    }
}

void SegmentationPlugin::drawDialogContent_( ImGuiContext* ctx )
{
    // What dialog can do changes as teeth are outlined, so step is told it anew
    publishStartWork_();

    if ( frameCount_ == 0 )
    {
        ++frameCount_;
        return;
    }

    // The short form is the actions alone; the full one adds the hints of keys in Simple, and Advanced has none
    if ( !isFullInterface_() )
    {
        drawSimpleContent_( ctx, false );
    }
    else
    {
        const std::string simpleTab = s_tr( "Simple" );
        const std::string advancedTab = s_tr( "Advanced" );
        if ( SI::UI::beginTabBar( "##SegmentationTabs", { simpleTab, advancedTab } ) )
        {
            if ( SI::UI::beginTabItem( simpleTab.c_str() ) )
            {
                drawSimpleContent_( ctx, true );
                SI::UI::endTabItem();
            }
            if ( SI::UI::beginTabItem( advancedTab.c_str() ) )
            {
                drawAdvancedContent_();
                SI::UI::endTabItem();
            }
            SI::UI::endTabBar();
        }
    }

    if ( drawCautionDialog_() )
    {
        if ( jawToResegment_ != JawType::Unknown )
        {
            /*
             *
             * EG.  For me it looks like Resegmentation must not be covered by Undo/Redo. We remove many objects
             * GS/Gingiva/Crowns/Teeth/ArchForm/Veneers etc. and this list will be extend. Resegmentation have Warning
             * message and user confirm action which is unable to restore. Thats why I prefer do not cover resegment_ by
             * undo/redo. I will be hard to support and too easy obtain non valid case after undo.
             */
            /*
            MR::AppendHistory<ResegmentJawActionSegmentation>(
                *this, jawToResegment_, jawPair_, DataModel::getTeeth( jawPair_, jawToResegment_ ),
                DataModel::getCrowns( jawPair_, jawToResegment_ ), DataModel::getArch( jawPair_, jawToResegment_ ) );
              */
            resegment_( jawToResegment_ );

            // since we do not have history for Resegmentation, we need to remove all history of previous segmentation
            clearSegmentationHistory_();
        }
    }

    std::string toothMenuName = "Tooth menu";
    if ( showToothMenu_ )
    {
        if ( !ImGui::IsPopupOpen( toothMenuName.c_str() ) )
        {
            ImGui::OpenPopup( toothMenuName.c_str() );
            showToothMenu_ = false;
        }
    }

    if ( ImGui::IsPopupOpen( toothMenuName.c_str() ) )
    {
        if ( ImGui::BeginPopup( toothMenuName.c_str() ) )
        {
            MLHELPERS_FINALLY(ImGui::EndPopup(););

            for ( const auto candidate : getAvaliableIdsForSelection_() )
            {
                std::ostringstream labelStr;
                labelStr << "Swap with " << candidate.fdi();
                if ( ImGui::Selectable( toString( candidate ).c_str() ) )
                {
                    assert( mappedSelections_.index()[selectedTooth_] );
                    const size_t selectionIndex = mappedSelections_[selectedTooth_];
                    assert( selectionIndex < selections_.size() );
                    MR::AppendHistory<SetToothIdActionSegmentation>( *this );
                    setIdForSelection_( selectionIndex, candidate );
                    checkAndEnumerateTeeth_();
                    ImGui::CloseCurrentPopup();
                }
            }
        }
    }
}

void SegmentationPlugin::createDialogStyle_()
{
    style_ = std::make_shared<SegmentationDialogStyle>();
}

std::shared_ptr<SegmentationDialogStyle> SegmentationPlugin::style() const
{
    return std::dynamic_pointer_cast<SegmentationDialogStyle>( style_ );
}

bool SegmentationPlugin::onSmilePluginEnable_()
{
    params_ = MLHelpers::getConfig<SegmentationPlugin::SegmentationParams, "technical.Segmentation">();

    const auto& webJobsParams = WebServices::getWebJobsParams();
    const auto& workflowParams = WebServices::getWorkflowSegmentationParams();
    aiServiceDev_.serviceIdx = webJobsParams.segmentationApi == WebServices::SegmentationApiType::workflowJobs ? 1 : 0;
    aiServiceDev_.methodIdx = workflowParams.method == WebServices::SegmentationMethod::cylindrical ? 1 : 0;
    aiServiceDev_.downloadDebugArtifacts = workflowParams.downloadDebugArtifacts;
    aiServiceDev_.lastDebugArtifactsFolder.clear();
    aiServiceDev_.occlusalModelId = workflowParams.occlusalModelId;
    aiServiceDev_.cylindricalModelId = workflowParams.cylindricalModelId;
    aiServiceDev_.initialized = true;

    if ( webJobsParams.segmentationApi == WebServices::SegmentationApiType::workflowJobs &&
         aiServiceDev_.models.empty() && !aiServiceDev_.modelsLoading )
    {
        loadWorkflowModels_();
    }

    angle_ = params_.rotationAngleInDegree * MR::PI_F / 180.f;
    labelsPlugin_ = TeethNumerationLabelsPlugin::instance();
    updateLabels_();

    frameCount_ = 0;

    loadJawPair_();

    if ( const auto toothChartPlugin = ToothChartPlugin::instance() )
    {
        auto textProvider = [this]() -> std::string
        {
            if ( jawPair_ )
            {
                bool labelRequired = false;
                labelRequired = labelRequired ||
                    ( DataModel::getJawScan( jawPair_, JawType::Upper ) &&
                      ( !isSegmentedAndHasCrown_( JawType::Upper ) ) );
                labelRequired = labelRequired ||
                    ( DataModel::getJawScan( jawPair_, JawType::Lower ) &&
                      ( !isSegmentedAndHasCrown_( JawType::Lower ) ) );
                if ( labelRequired )
                    return std::string( _tr( "Please set the missing teeth by clicking on them" ) );
            }
            return {};
        };
        toothChartPlugin->setAdditionalInfoCallback( textProvider );
        toothChartPlugin->setSegmentationMode( true );
    }

    if ( isCaseFullySegmented_() )
    {
        switchJaw_( sGetJawTypeForNextSegmentation( jawPair_ ) );
    }

    autoAiSegmentation_();

    DataModel::StageController::instance().setBlocked( true );

    if ( const auto toothChartPlugin = ToothChartPlugin::instance() )
    {
        toothChartPlugin->enable( false );
        toothChartPlugin->setOnStatusChangeCallback(
            [this]( ToothID id, ToothChartStatus status, ToothChartStatus oldStatus )
            { updateToothStatus_( id, status, oldStatus ); } );
        toothChartPlugin->enable( true );
    }
    const auto bottomPanel = BottomPanelController::instance();
    if ( bottomPanel )
        bottomPanel->setState( BottomPanelController::UiState::ToothChart );

    return true;
}

bool SegmentationPlugin::onSmilePluginDisable_()
{
    if ( const auto step = sSegmentationStep() )
        step->setStartWork( std::nullopt );

    if ( !segmentationCloseHandled_ && segmentsReady_ && !isSegmentedAndHasCrown_( jawType_ ) )
        commitSegmentation_( false );

    reset_();

    CameraUtils::setFrontView( viewer->viewport().id );

    const auto bottomPanel = BottomPanelController::instance();
    if ( bottomPanel )
        bottomPanel->setState( BottomPanelController::UiState::None );

    DataModel::StageController::instance().setBlocked( false );

    toothOrder_.clear();
    mappedSelections_.clear();
    jawToResegment_ = JawType::Unknown;
    jawPair_ = nullptr;
    selectedContour_ = {};
    if ( const auto toothChartPlugin = ToothChartPlugin::instance() )
    {
        toothChartPlugin->enable( false );
        toothChartPlugin->setOnStatusChangeCallback( nullptr );
        toothChartPlugin->setAdditionalInfoCallback( nullptr );
        toothChartPlugin->setSegmentationMode( false );
    }

    return true;
}

bool SegmentationPlugin::shouldRunModalDialog_()
{
    closeAfterPressNo_ = false;
    if ( PluginParent::shouldRunModalDialog_() )
        return true;
    if ( segmentationCloseHandled_ || !segmentsReady_ || isSegmentedAndHasCrown_( jawType_ ) ||
         isFastForwardInProgress() )
        return false;
    modalDialogData_ = {
        .dialogType = HelpersUI::ModalDialogType::YesNo,
        .name = HelpersUI::getPluginRibbonName( this ) + s_tr( " Warning!" ),
        .texts = { s_tr( "Apply segmentation?" ) },
        .okYesCallback =
            [this]()
        {
            segmentationCloseHandled_ = true;
            commitSegmentation_( false );
        },
        .noCallback = [this]() { segmentationCloseHandled_ = true; },
    };
    closeAfterPressNo_ = true;
    return true;
}

void SegmentationPlugin::clearHistoryOnDisable_()
{
    clearSegmentationHistory_();
}

Workflow::IWorkflowState::Work SegmentationPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto step = sSegmentationStep();
    if ( !step || !isAvailable() )
        return {};

    // Fast Forward asks right after opening, before a frame publishes what dialog can do
    publishStartWork_();
    auto work = step->hasWork( jawPair );
    // Closed dialog is opened by Next first; step's own run is for caller without dialogs
    if ( !isActive() )
        work.callback = {};
    return work;
}

void SegmentationPlugin::publishStartWork_()
{
    if ( const auto step = sSegmentationStep() )
        step->setStartWork( isActive() ? std::optional<std::function<void()>>( getAssignCallback_() ) : std::nullopt );
}

std::function<void()> SegmentationPlugin::getAssignCallback_()
{
    if ( segmentsReady_ )
    {
        return [&]()
        {
            commitSegmentation_( true );
            autoAiSegmentation_();
        };
    }
    else if ( jawScan_ && selections_.empty() && disableAISegmentationReason_().empty() )
    {
        return [&]()
        {
            startAiSegmentation_();
        };
    }
    return {};
}

void SegmentationPlugin::reset_()
{
    Logs::info( "Reset data" );
    pickPointManager_.reset();

    clearPath_();

    if ( jawScan_ )
    {
        jawScan_->setColoringType( oldColoringType_ );
        jawScan_->setFacesColorMap( std::move( oldColorMap_ ) );

        jawScan_->setPickable( true, MR::ViewportMask::all() );
        jawScan_ = nullptr;
        oldMeshPtr_ = nullptr;
        oldMesh_ = {};
    }

    selections_.clear();
    mappedBitSets_.clear();
    currentSelectionIndex_ = 0;

    segmentsReady_ = false;
    segmentationCloseHandled_ = false;
    showToothMenu_ = false;
    colorMapAggregator_.reset();
    removeLabels_();
}

bool SegmentationPlugin::setupToothNumerationMenu_( ToothID tid )
{
    if ( !isSegmentedAndHasCrown_( jawType_ ) )
    {
        showToothMenu_ = true;
        selectedTooth_ = tid;
        return true;
    }
    else
    {
        MR::pushNotification(
            { .text = s_tr( "Press `Reset` for allow teeth numeration" ), .type = MR::NotificationType::Warning } );
        return false;
    }
}
bool SegmentationPlugin::trySetupToothNumerationMenu_( MR::FaceId face )
{
    for ( const auto& tooth : mappedBitSets_ )
    {
        if ( tooth->test( face ) )
        {
            return setupToothNumerationMenu_( tooth.id() );
        }
    }
    return false;
}

void SegmentationPlugin::postDraw_()
{
    if ( params_.drawDeleteButtonsIn3D )
    {
        drawGui2D_DeleteButtons_();
    }

    if ( ( params_.toothNumberLabelMode == ToothNumberLabelMode::ButtonGui2D ) && ( labelsActive_ ) )
    {
        drawGui2D_TeethNumeration_();
    }
}

bool SegmentationPlugin::onMouseDown_( MR::MouseButton btn, int /*modifiers*/ )
{
    auto handleAddToAdjustedContour = [this]()
    {
        if ( currentSelectionIndex_ >= 0 && ImGui::IsKeyDown( addPointHotKey ) &&
             selections_[currentSelectionIndex_].isOrderedCountour )
        {
            MR::pushNotification(
                { .text = s_tr(
                      "It is not possible to add point to adjusted contour. Use existing points, or resegment current tooth." ),
                  .type = MR::NotificationType::Warning } );
            return true;
        }
        return false;
    };

    auto [obj, pick] = viewer->viewport().pick_render_object();
    if ( obj == jawScan_ )
    {
        if ( btn == MR::MouseButton::Right && labelsActive_ &&
             params_.toothNumberLabelMode == ToothNumberLabelMode::ObjectLabel )
        {
            bool isProcessed = trySetupToothNumerationMenu_( pick.face );
            if ( isProcessed )
                return true;
        }
        else if ( btn == MR::MouseButton::Left )
        {
            if ( !this->fineTuneMode_ )
            {
                if ( handleAddToAdjustedContour() )
                {
                    return true;
                }
                auto selectionIndex = testSelection_( pick.face );
                if ( selectionIndex >= 0 )
                {
                    bool addPoint = ImGui::IsKeyDown( addPointHotKey );
                    if ( selections_[selectionIndex].aiSegmented_ )
                    {
                        if ( addPoint )
                        {
                            MR::pushNotification(
                                { .text = s_tr(
                                      "It is not possible to add point to AI segmented contour. Use fine tune, or resegment current tooth." ),
                                  .type = MR::NotificationType::Warning } );
                        }
                        return true;
                    }

                    if ( addPoint && currentSelectionIndex_ == selectionIndex )
                        return false;

                    MR::AppendHistory<ChangePickedPointsActionSegmentation>(
                        *this, selections_, currentSelectionIndex_ );

                    currentSelectionIndex_ = selectionIndex;
                    updateSelection_();
                    visualizeSelection_();
                    handlePickPoint_ = true;
                    return true;
                }
            }
        }
    }

    if ( !fineTuneMode_ && handleAddToAdjustedContour() )
    {
        return true;
    }

    return false;
}

int SegmentationPlugin::testSelection_( const MR::FaceId& face ) const
{
    for ( int i = 0; i < selections_.size(); ++i )
    {
        if ( selections_[i].markedBitSet.test( face ) && jawPair_ && jawPair_->getGlobalFacialDirection() &&
             jawPair_->getGlobalOcclusalDirection() )
        {
            return i;
        }
    }
    return -1;
}

bool SegmentationPlugin::isSegmentedAndHasCrown_( const JawType& jawType ) const
{
    return hasCrowns( jawPair_, jawType );
}

bool SegmentationPlugin::isCaseFullySegmented_() const
{
    for ( const JawType jawType : DataModel::getJawTypes( jawPair_ ) )
        if ( !hasCrowns( jawPair_, jawType ) )
            return false;
    return true;
}

void SegmentationPlugin::loadJawPair_()
{
    selectedColor_ = MR::Color( params_.selectedSegmentColour );
    jawPair_ = DataModel::getActiveJawPair();

    switchJawOrShowCrowns_();
}

void SegmentationPlugin::switchJawOrShowCrowns_()
{
    removeLabels_();
    if ( !isCaseFullySegmented_() )
        switchJaw_( sGetJawTypeForNextSegmentation( jawPair_ ) );
    else
    {
        jawType_ = JawType::Upper; // sGetJawTypeForNextSegmentation(); - gets Unknown for segmented cases
        reset_();
        // showCrowns_();
        showSegmentedJaw_();
    }
}

void SegmentationPlugin::switchJaw_( const JawType type, const bool needReset /* = true */ )
{
    Logs::info( "Switch jaw, {}", toString( type ) );

    // Whichever way out is taken below, the jaw the plugin ends on is the one the application shows as
    // active - the switches of the dialog, the automatic advance and the undo all pass through here.
    MR_FINALLY
    {
        if ( jawType_ != JawType::Unknown )
            ActiveJaw::set( jawType_ );
    };

    if ( needReset )
        reset_();

    occlusalDir_ = DataModel::getJawOcclusalDirectionLocal( jawPair_, type );
    facialDir_ = DataModel::getJawFacialDirectionLocal( jawPair_, type );

    jawType_ = type;

    // setup view for fully segmented case
    if ( jawType_ == JawType::Unknown )
    {
        unknownView_();
        // select upper jaw to have reset available
        if ( ( jawScan_ = DataModel::getJawScan( jawPair_, JawType::Upper ) ) != nullptr )
        {
            jawType_ = JawType::Upper;
            oldMeshPtr_ = jawScan_->sharedMesh();
            oldMesh_ = *oldMeshPtr_;
        }
        return;
    }

    auto jaw = DataModel::getJaw( jawPair_, jawType_ );

    if ( !jaw )
        return; // single arch suport

    jaw->setVisible( true );
    auto switchOffJaw = DataModel::getJaw( jawPair_, getOppositeJaw( jawType_ ) );
    if ( switchOffJaw )
        switchOffJaw->setVisible( false );

    jawScan_ = DataModel::getJawScan( jawPair_, jawType_ );
    jawScan_->setVisible( true );
    oldMeshPtr_ = jawScan_->sharedMesh();
    oldMesh_ = *oldMeshPtr_;

    // If requested jaw is not segmented, configure plugin for segmentation jobs.
    if ( !isSegmentedAndHasCrown_( type ) )
    {
        oldColoringType_ = jawScan_->getColoringType();
        oldColorMap_ = jawScan_->getFacesColorMap();

        enablePicking_();
        handlePickPoint_ = true;

        if ( jawPair_->getToothChart().count( ToothChartStatus::Exist, DentalBitset::Presets::jawTeeth( jawType_ ) ) ==
             0 )
        {
            handlePickPoint_ = false;
            selections_.clear();
            currentSelectionIndex_ = -1;
        }

        colorMapAggregator_.reset();
        colorMapAggregator_.setDefaultColor( MR::SceneColors::get( MR::SceneColors::UnselectedObjectMesh ) );
        jawScan_->setColoringType( MR::ColoringType::FacesColorMap );
        jawScan_->setFacesColorMap( colorMapAggregator_.aggregate( jawScan_->meshPtr()->topology.getValidFaces() ) );
        if ( fineTuneMode_ )
            setFineTuneMode_( false );

        if ( jawType_ == JawType::Upper )
        {
            auto bottomView = CameraUtils::CameraDirection::getBottomView();
            auto rotation = MR::AffineXf3f::linear(
                MR::Matrix3f::rotation( bottomView.up, params_.initialCameraAngleDegree * MR::PI_F / 180.f ) );
            bottomView.dir = rotation( bottomView.dir );
            CameraUtils::setCamera(
                viewer->viewport().id, bottomView.dir, bottomView.up, params_.initialCameraFitDataScale );
            auto cameraTranslation = viewer->viewport().getParameters().cameraTranslation;
            cameraTranslation += bottomView.up * params_.initialCameraMove;
            viewer->viewport().setCameraTranslation( cameraTranslation );
        }
        else
        {
            auto topView = CameraUtils::CameraDirection::getTopView();
            auto rotation = MR::AffineXf3f::linear(
                MR::Matrix3f::rotation( topView.up, params_.initialCameraAngleDegree * MR::PI_F / 180.f ) );
            topView.dir = rotation( topView.dir );
            CameraUtils::setCamera( viewer->viewport().id, topView.dir, topView.up, params_.initialCameraFitDataScale );
            auto cameraTranslation = viewer->viewport().getParameters().cameraTranslation;
            cameraTranslation -= topView.up * params_.initialCameraMove;
            viewer->viewport().setCameraTranslation( cameraTranslation );
        }

        setSelectionFromJaw_();

        if ( noOcclusialFacialAxis_() )
        {
            startAiSegmentation_();
        }
    }
    else
    {
        if ( fineTuneMode_ )
            setFineTuneMode_( false );

        unknownView_();
    }
}

bool SegmentationPlugin::noOcclusialFacialAxis_()
{
    return !jawPair_->getGlobalFacialDirection() || !jawPair_->getGlobalOcclusalDirection();
}

void SegmentationPlugin::enablePicking_()
{
    disconnect(); // this is for execution onMouseDown_() first
    connect( viewer );

    if ( pickPointManager_ )
        pickPointManager_.reset();

    // connect Contours Widget
    auto onPointAdd = [this]( const std::shared_ptr<MR::VisualObject>, int index )
    {
        if ( fineTuneMode_ )
            return;
        if ( handlePickPoint_ )
            updateContour_(
                ( index < pickPointManager_->getSurfaceContour( jawScan_ ).size() - 1 ) ? ActionType::Insert
                                                                                        : ActionType::Add );
    };

    auto onPointRemove = [this]( const std::shared_ptr<MR::VisualObject>, int )
    {
        if ( fineTuneMode_ )
            return;

        updateContour_( ActionType::Remove );
    };

    auto onPointMoveFinish = [this]( const std::shared_ptr<MR::VisualObject>, int )
    {
        if ( fineTuneMode_ )
            return;

        if ( handlePickPoint_ )
            updateContour_( ActionType::Change );
    };

    auto onPointMove = []( const std::shared_ptr<MR::VisualObject>, int ) {
    };

    auto isValid = [this]( const MR::VisualObject* o, MR::ViewportMask ) -> bool
    {
        if ( !handlePickPoint_ )
            return false;
        if ( noOcclusialFacialAxis_() )
            return false;

        return dynamic_cast<const MR::VisualObject*>( jawScan_.get() ) == o;
    };

    pickPointManager_ = std::make_shared<MR::PickPointManager>();
    applyContoursWidgetLook( *pickPointManager_ );
    pickPointManager_->params.onPointAdd = onPointAdd;
    pickPointManager_->params.onPointMoveStart = onPointMove;
    pickPointManager_->params.onPointMoveFinish = onPointMoveFinish;
    pickPointManager_->params.onPointRemove = onPointRemove;
    pickPointManager_->params.pickPredicate = isValid;
    pickPointManager_->params.startDraggingJustAddedPoint = false;
    pickPointManager_->params.historyNameSuffix = "(Segmentation Plugin)";
    pickPointManager_->params.surfacePointParams.radius = params_.contourControlPointRadius;
    pickPointManager_->params.widgetDeletePointMod = GLFW_MOD_ALT;
    pickPointManager_->params.writeHistory = false;
    handlePickPoint_ = true;
}

void SegmentationPlugin::visualizeSelection_()
{
    colorMapAggregator_.reset();
    colorMapAggregator_.setDefaultColor( MR::SceneColors::get( MR::SceneColors::UnselectedObjectMesh ) );
    jawScan_->clearTeethAreaPoints();

    for ( int i = 0; i < selections_.size(); ++i )
    {
        if ( !selections_[i].markedBitSet.any() )
            continue;

        MR::FaceColorMapAggregator::PartialColorMap partialColorMap;
        partialColorMap.elements = selections_[i].markedBitSet;
        auto color = ( i == currentSelectionIndex_ ) ? selectedColor_ : sGetSegmentColor( params_.segmentColors, i );
        partialColorMap.colorMap =
            MR::FaceColorMapAggregator::ColorMap( int( partialColorMap.elements.find_last() ) + 1, color );
        colorMapAggregator_.pushBack( partialColorMap );
    }

    jawScan_->setColoringType( MR::ColoringType::FacesColorMap );
    jawScan_->setFacesColorMap( colorMapAggregator_.aggregate( jawScan_->meshPtr()->topology.getValidFaces() ) );
}

std::vector<MR::Vector3f> SegmentationPlugin::getPath_(
    const bool forceUpdateMarkedBitSet, int selectionIndex /*= -1*/, int pointIndex /*= -1*/ )
{
    int targetSelection = fineTuneMode_ ? selectionIndex : currentSelectionIndex_;
    std::vector<MR::Vector3f> points;
    if ( targetSelection < 0 )
    {
        assert( false ); // selected index must be valid in getPath() !
        return points;
    }
    std::optional<MR::Vector3f> lastPoint;
    const auto& mesh = *jawScan_->meshPtr();

    auto& selection = selections_[targetSelection];
    selection.pickedPoints.clear();
    std::shared_ptr<MR::PickPointManager> targetPickPointManager =
        fineTuneMode_ ? selection.pickPointManager : pickPointManager_;
    std::vector<MR::EdgeId> edges;
    for ( const auto& pickedPoint : targetPickPointManager->getSurfaceContour( jawScan_ ) )
    {
        auto mtp = pickedPoint->getCurrentPositionMeshTriPoint();
        edges.push_back( mtp.e );
        selection.pickedPoints.push_back( mtp );
    }

    auto edgeMetric = MR::edgeTableSymMetric( mesh.topology, MR::edgeCurvMetric( mesh ) );

    if ( selection.isOrderedCountour == false )
    {
        auto selectedContourResult = MR::surroundingContour( mesh, edges, edgeMetric, -occlusalDir_ );
        if ( selectedContourResult )
            selectedContour_ = selectedContourResult.value();
        else
            return {};
    }
    else
    {
        auto sz = selection.pickedPoints.size();
        MR::EdgePath res;
        for ( int i = 0; i < sz; ++i )
        {
            MR::VertId startPoint = mesh.topology.org( selection.pickedPoints[i].e );
            auto finishPointIndex = ( i + 1 < sz ) ? i + 1 : 0;
            MR::VertId finishPoint = mesh.topology.org( selection.pickedPoints[finishPointIndex].e );

            sAppend( res, MR::buildSmallestMetricPathBiDir( mesh.topology, edgeMetric, startPoint, finishPoint ) );

            if ( pointIndex != -1 && i == sPositiveMod( pointIndex - 1, static_cast<int>( sz ) ) )
            {
                fineTuneMovedContourPoint_ = jawScan_->meshPtr()->topology.dest( res[res.size() - 1] );
            }
        }
        selectedContour_ = res;
    }
    selectedContour_ = extractLongestClosedLoop( mesh, selectedContour_ );

    if ( selection.markedBitSet.count() == 0 || forceUpdateMarkedBitSet )
    {
        auto selectionBitSet = MR::fillContourLeftByGraphCut( mesh.topology, selectedContour_, edgeMetric );
        auto selectionOutBitSet = mesh.topology.getValidFaces() - selectionBitSet;
        if ( std::abs( mesh.area( &selectionBitSet ) ) <= std::abs( mesh.area( &selectionOutBitSet ) ) )
            selection.markedBitSet = selectionBitSet;
        else
            selection.markedBitSet = selectionOutBitSet;
        auto boundaryFaces = mesh.topology.findBdFaces();
        MR::expand( mesh.topology, boundaryFaces, 1 );
        selection.markedBitSet = selection.markedBitSet - boundaryFaces;
    }

    for ( auto& e : selectedContour_ )
    {
        const auto ori = mesh.orgPnt( e );
        points.push_back( ori );
        if ( !lastPoint )
        {
            lastPoint = ori;
        }
    }
    if ( lastPoint )
    {
        points.push_back( *lastPoint );
    }
    return points;
}

void SegmentationPlugin::updatePathPolyline_(
    const bool forceUpdateMarkedBitSet, int selectionIndex /*= -1*/, int pointIndex /*= -1*/ )
{
    Logs::info( "Update segmentation polyline" );
    if ( fineTuneMode_ && selectionIndex < 0 )
        return;

    auto polyline = std::make_shared<MR::Polyline3>();
    auto points = getPath_( forceUpdateMarkedBitSet, selectionIndex, pointIndex );

    if ( !points.empty() )
        polyline->addFromPoints( points.data(), points.size(), false );
    if ( fineTuneMode_ )
        selections_[selectionIndex].objPath->setPolyline( polyline );
    else
        objPath_->setPolyline( polyline );
}

void SegmentationPlugin::clearPath_()
{
    if ( objPath_ )
        objPath_->detachFromParent();
    objPath_.reset();
}

void SegmentationPlugin::removePoint_()
{
    Logs::info( "Remove point" );

    clearPath_();
    selections_[currentSelectionIndex_].pickedPoints.clear();
    selections_[currentSelectionIndex_].markedBitSet = {};

    segmentsReady_ = false;
    labelsActive_ = false;
    removeLabels_();
}

void SegmentationPlugin::saveSelectedContour_()
{
    bool hasEmpty = false;
    for ( int i = 0; i < selections_.size(); ++i )
    {
        if ( selections_[i].markedBitSet.empty() )
        {
            hasEmpty = true;
            currentSelectionIndex_ = i;
        }
    }

    if ( !hasEmpty )
        addSelection_();
}

void SegmentationPlugin::addSelection_()
{
    Selection newSelection;
    selections_.push_back( newSelection );
    currentSelectionIndex_ = static_cast<int>( selections_.size() - 1 );
}

void SegmentationPlugin::updatePickedPoints_()
{
    if ( selections_.size() == 0 )
        selections_.push_back( {} );
    auto& currentSelection = selections_[currentSelectionIndex_];
    currentSelection.pickedPoints.clear();
    for ( const auto& pickedPoint : pickPointManager_->getSurfaceContour( jawScan_ ) )
    {
        auto mtp = pickedPoint->getCurrentPositionMeshTriPoint();
        currentSelection.pickedPoints.push_back( mtp );
    }
}

void SegmentationPlugin::updateContour_( ActionType type, bool saveHistory /*= true*/, int pointIndex /*= -1*/ )
{
    if ( updateInProgress_ )
        return;

    bool addPoint = ImGui::IsKeyDown( addPointHotKey );
    std::shared_ptr<MR::PickPointManager> pickPointManager = pickPointManager_;
    if ( fineTuneMode_ )
    {
        auto& selection = selections_[currentSelectionIndex_];
        if ( selection.pickedPoints.empty() )
            return;
        pickPointManager = selection.pickPointManager;
    }
    if ( !pickPointManager )
        return;

    if ( saveHistory )
        MR::AppendHistory<ChangePickedPointsActionSegmentation>( *this, selections_, currentSelectionIndex_ );

    auto pickPointsCount = pickPointManager->getSurfaceContour( jawScan_ ).size();

    if ( ( pickPointsCount > 2 || selections_.size() == 0 || allJawAIsegmented_() || handleSegmentModeOn_ ) &&
         !addPoint && ( type == ActionType::Add || type == ActionType::Insert ) )
    {
        if ( ( segmentsReady_ ) && ( params_.blockPickIfAllAllowedSegmentsDone ) )
        {
            updateInProgress_ = true;
            pickPointManager->removePoint( jawScan_, static_cast<int>( pickPointsCount - 1 ) );
            updateInProgress_ = false;

            MR::pushNotification(
                { .text =
                      s_tr( "No more segments needed. Segments count equal teeth count, press Accept to make crowns." ),
                  .type = MR::NotificationType::Warning } );

            return;
        }
        else
        {
            saveSelectedContour_();
            if ( selections_.size() != 1 )
            {
                updateInProgress_ = true;
                while ( pickPointManager->getSurfaceContour( jawScan_ ).size() != 1 )
                    pickPointManager->removePoint( jawScan_, 0 );
                updateInProgress_ = false;
                pickPointsCount = pickPointManager->getSurfaceContour( jawScan_ ).size();

                removePoint_();
                handleSegmentModeOn_ = false;
            }
        }
    }

    if ( type == ActionType::Add )
    {
        if ( pickPointsCount > 1 || handleSegmentModeOn_ )
        {
            if ( !fineTuneMode_ )
            {
                if ( !objPath_ )
                {
                    objPath_ = std::make_shared<MR::ObjectLines>();
                    objPath_->setName( "Path" );
                    objPath_->setLineWidth( 2.0f );
                    objPath_->setAncillary( true );
                    objPath_->setFrontColor( MR::Color::black(), false );
                    jawScan_->addChild( objPath_ );
                }

                updatePathPolyline_( true );
            }
        }
        else
        {
            updatePickedPoints_();
            pickPointsCount = pickPointManager->getSurfaceContour( jawScan_ ).size();
        }
    }
    if ( type == ActionType::Insert )
    {
        if ( pickPointsCount == 0 || pickPointsCount == 1 )
        {
            removePoint_();
        }
        else
        {
            updatePathPolyline_( true );
        }
    }
    if ( type == ActionType::Remove && ( !this->fineTuneMode_ ) )
    {
        if ( objPath_ )
        {
            if ( pickPointsCount == 0 || pickPointsCount == 1 )
            {
                removePoint_();
            }
            else
            {
                updatePathPolyline_( true );
            }
        }
        else
        {
            if ( pickPointsCount == 0 && selections_.size() > 1 )
            {
                selections_.erase( selections_.begin() + currentSelectionIndex_ );
                currentSelectionIndex_ = static_cast<int>( selections_.size() ) - 1;
                updateSelection_();
            }
        }
    }
    if ( type == ActionType::Change )
    {
        if ( objPath_ && ( !this->fineTuneMode_ ) )
        {
            if ( pickPointsCount == 0 || pickPointsCount == 1 )
            {
                removePoint_();
            }
            else
            {
                updatePathPolyline_( true );
            }
        }
        if ( fineTuneMode_ )
        {
            if ( pickPointsCount == 0 || pickPointsCount == 1 )
            {
                removePoint_();
            }
            else
            {
                updatePathPolyline_( true, currentSelectionIndex_, pointIndex );
            }
        }
    }

    visualizeSelection_();

    if ( ( pickPointsCount == 1 ) && ( type == ActionType::Add ) )
        changeCameraOrientation_();

    if ( pickPointsCount > 1 )
        checkAndEnumerateTeeth_();
}

bool SegmentationPlugin::isFullySegmented_() const
{
    if ( jawType_ == JawType::Upper )
    {
        if ( jawPair_->getToothChart().count( ToothChartStatus::Exist, DentalBitset::Presets::upperTeeth() ) ==
             selections_.size() )
            return true;
        else
            return false;
    }
    else if ( jawType_ == JawType::Lower )
    {
        if ( jawPair_->getToothChart().count( ToothChartStatus::Exist, DentalBitset::Presets::lowerTeeth() ) ==
             selections_.size() )
            return true;
        else
            return false;
    }
    return false;
}

void SegmentationPlugin::checkAndEnumerateTeeth_()
{
    removeLabels_();
    if ( isFullySegmented_() || params_.allowManualTeethNumerationForNonFullArch )
        enumerateTeeth_();
    else
    {
        segmentsReady_ = false;
    }
}

// For smart enumeration we must manually segment First and Last ToothId in a range. All teeth inside this range will be
// enumerate automatically. SmartEnumerator called consequently for each crown. So toothOrderBeforeIndex complite before
// index only.
std::optional<ToothID> SegmentationPlugin::smartEnumerator_(
    const int index, const AnglesEnumerator& anglesWithIndexes, const DentalBitset& /*freeToothIds*/ )
{
    ToothID startTID;
    ToothID finishTID;
    // used only if current segment is free ( non marked manuall ). I.e. start from 1.
    int availableFreeSegmentsWithinRange = 1;

    // Create const link for class data protection.
    const auto& toothOrderBeforeIndex = toothOrder_;
    const auto& selections = selections_;

    // 1) Enumeration pass crown by crown. So for check lower bound we just need check that previous crown has a
    // real number. So Check that previous crown number. Index less than 0 is a mistake
    if ( index <= 0 )
        return std::nullopt; // First element cant be enumerate automatically.

    const auto previousIndex = index - 1;
    if ( toothOrderBeforeIndex.size() <= previousIndex )
    {
        Logs::error(
            "Segmentation::SmartEnumerator toothOrderBeforeIndex have illegal size. index:{} size:{}", index,
            toothOrderBeforeIndex.size() );
        return std::nullopt;
    }
    startTID = toothOrderBeforeIndex[previousIndex];
    if ( !startTID.isValid() )
        return std::nullopt; // Prev. element have illegal number, so smart enumeration can not be implemented.
    Logs::trace( "Find startTID: {}, previousIndex:{}, index: {} ", startTID.fdi(), previousIndex, index );
    // 2) Try to find end range (finishTID). run across anglesWithIndexes and check TID in Selections array.
    auto nextIndex = index + 1;
    while ( nextIndex < anglesWithIndexes.size() )
    {
        auto selectionIndex = anglesWithIndexes[nextIndex].second;
        if ( selectionIndex >= selections.size() )
        {
            Logs::error(
                "Segmentation::SmartEnumerator invalid data into anglesWithIndexes or selections. index:{} size:{}",
                selectionIndex, selections.size() );
            return std::nullopt;
        }
        auto tid = selections[selectionIndex].tid;
        if ( tid.isValid() )
        {
            finishTID = tid;
            Logs::trace( "Find finishTID: {}, nextIndex:{}, index: {} ", finishTID.fdi(), nextIndex, index );
            break;
        }
        else
        {
            // Pre-calculate number of available Free Segments Within Range for compare in a future step.
            ++availableFreeSegmentsWithinRange;
        }
        ++nextIndex;
    }

    if ( !finishTID.isValid() )
        return std::nullopt; // finishTID do not found

    // 3) Calculate and compare requested teeth count in marked range and number of available segments.
    // In the first version of smart algorithms, we do not support ToothChart information about missing teeth. It
    // supported in a main algorithm of numeration.
    int requestedFreeTeethCount = std::abs( finishTID.universal() - startTID.universal() ) - 1;

    // Enumeration possible and need only in case of availableFreeSegmentsWithinRange and requestedFreeTeethCount is
    // equal. ( requestedFreeTeethCount > 0 ) for protection divison to 0.
    if ( ( availableFreeSegmentsWithinRange == requestedFreeTeethCount ) && ( requestedFreeTeethCount > 0 ) )
    {
        // Once again. We must enumerate one by one, iteratively go throw the arch. So, for calculate a number of
        // current tooth we just need add +-1 to StartTID universal number.
        int oneToothShiftInCorrectDirection =
            ( finishTID.universal() - startTID.universal() ) / std::abs( finishTID.universal() - startTID.universal() );
        auto curretnToothId = ToothID::fromUniversal( startTID.universal() + oneToothShiftInCorrectDirection );
        Logs::trace(
            "Find curretnToothId: {}, oneToothShiftInCorrectDirection:{}, index: {} ", curretnToothId.fdi(),
            oneToothShiftInCorrectDirection, index );

        // Check thats given number not already used
        for ( const auto& selection : selections )
        {
            if ( selection.tid == curretnToothId )
            {
                Logs::warn(
                    "Segmentation::SmartEnumerator problem id:{} needs to be added for tooth in range, but this id already assign to another segment.",
                    curretnToothId.fdi() );
                return std::nullopt; // curretnToothId already assign
            }
        }
        return curretnToothId;
    }
    else
    {
        // unable calculate tooth id due to  available and requested are not equal
        return std::nullopt;
    }
}

void SegmentationPlugin::enumerateTeeth_()
{
    int validTeethCount = 0;
    Logs::info( "Match segments with teeth ids" );
    std::vector<MR::Vector3f> bitSetsCenters( selections_.size() );
    const auto& mesh = *jawScan_->meshPtr();

    // This is `old` enumeration method, which request missing teeth list from ToothChart.
    // So use only availableNumbers
    constexpr bool toothChartAvailableNumbersOnly = true;
    const DentalBitset avaliableIds = getAvaliableIdsForSelection_( toothChartAvailableNumbersOnly );
    DentalBitset freeToothIds = avaliableIds;
    for ( int i = 0; i < selections_.size(); i++ )
    {
        bitSetsCenters[i] = mesh.computeBoundingBox( &selections_[i].markedBitSet ).center();
        const auto toothId = selections_[i].tid;
        if ( toothId.isValid() && freeToothIds[toothId] )
        {
            freeToothIds.remove( toothId );
        }
    }

    auto center = mesh.getBoundingBox().center();
    auto occlusal = MR::Plane3f::fromDirAndPt( occlusalDir_, center );
    MR::Vector3f leftRightDir = MR::cross( facialDir_, occlusalDir_ );
    AnglesEnumerator anglesWithIndexes( bitSetsCenters.size() );

    for ( auto i = 0; i < bitSetsCenters.size(); i++ )
    {
        auto projection = occlusal.project( bitSetsCenters[i] );
        auto vec = projection - center;
        float x = MR::dot( leftRightDir, vec );
        float y = MR::dot( facialDir_, vec );
        float angle = std::atan2( x, y );
        anglesWithIndexes[i] = { angle, i };
    }

    std::sort(
        anglesWithIndexes.begin(), anglesWithIndexes.end(),
        []( const auto& a, const auto& b ) { return a.first < b.first; } );

    toothOrder_.clear();
    mappedSelections_.clear();
    mappedBitSets_.clear();

    auto isArchFull = isFullySegmented_();
    int nextNonValidTootdIdIndex = ToothID::MAX_VALID_INDEX + 1;

    for ( int index = 0; index < anglesWithIndexes.size(); ++index )
    {
        const auto& it = anglesWithIndexes[index];
        const size_t selectionIndex = it.second;
        auto& selection = selections_[selectionIndex];
        ToothID toothId = selection.tid;
        if ( !toothId.isValid() || !avaliableIds[selection.tid] )
        {
            if ( isArchFull )
            {
                assert( !freeToothIds.empty() );
                toothId = *freeToothIds.begin();
                freeToothIds.remove( toothId );
            }
            else
            {
                auto smartNumber = smartEnumerator_( index, anglesWithIndexes, freeToothIds );
                if ( smartNumber && DataModel::getToothStatus( jawPair_, *smartNumber ) != ToothChartStatus::NotExist )
                    toothId = *smartNumber;
                else
                    toothId = ToothID::fromIndex( ++nextNonValidTootdIdIndex );
            }
            selection.tid = toothId;
        }
        if ( toothId.isValid() )
            ++validTeethCount;
        mappedBitSets_[toothId] = selection.markedBitSet;
        toothOrder_.push_back( toothId );
        mappedSelections_[toothId] = selectionIndex;
    }

    if ( ( !segmentsReady_ ) && ( isCaseFullySegmented_() ) )
    {
        if ( jawType_ == JawType::Upper )
        {
            const auto& camera = CameraUtils::CameraDirection::getBottomView();
            CameraUtils::setCamera( viewer->viewport().id, camera.dir, camera.up, params_.finalCameraFitDataScale );
        }
        else
        {
            const auto camera = CameraUtils::CameraDirection::getTopView();
            CameraUtils::setCamera( viewer->viewport().id, camera.dir, camera.up, params_.finalCameraFitDataScale );
        }
    }

    showLabels_();

    segmentsReady_ = ( validTeethCount >= params_.minimumValidTeethCountForGoNext );
    segmentationCloseHandled_ = false;
}

void SegmentationPlugin::updateLabels_()
{
    removeLabels_();
    if ( labelsPlugin_ )
        labelsPlugin_->updateLabels();
}

void SegmentationPlugin::showLabels_()
{
    if ( labelsPlugin_ )
    {
        if ( params_.toothNumberLabelMode == ToothNumberLabelMode::ButtonGui2D )
        {
            labelsPlugin_->labelType = params_.toothNumberLabelMode;
        }

        labelsPlugin_->createLabels( mappedBitSets_, jawScan_ );
        labelsActive_ = true;
    }
    else
        labelsActive_ = false;
}

void SegmentationPlugin::removeLabels_()
{
    if ( labelsPlugin_ )
    {
        labelsPlugin_->removeLabels();
    }
}

void SegmentationPlugin::drawGui2D_TeethNumeration_()
{
    if ( labelsPlugin_ )
    {
        auto toothIDPressed = labelsPlugin_->redrawGui2d();
        if ( toothIDPressed )
            setupToothNumerationMenu_( *toothIDPressed );
    }
}

void SegmentationPlugin::changeCameraOrientation_()
{
    const auto jaw = DataModel::getJaw( jawPair_, jawType_ );
    const MR::Mesh& mesh = *jawScan_->meshPtr();

    auto edge = pickPointManager_->getSurfaceContour( jawScan_ )[0]->getCurrentPositionMeshTriPoint().e;
    const MR::Vector3f viewPoint = mesh.orgPnt( edge );

    auto occlusal = MR::Plane3f::fromDirAndPt( occlusalDir_, { 0, 0, 0 } );

    // Depended from camera pos and raycast to center;
    auto center = mesh.getBoundingBox().center();
    const auto& facial = facialDir_;
    auto normal = -occlusalDir_;

    if ( MR::dot( facial, center - viewPoint ) > 0 )
    {
        center = center - facial * MR::dot( facial, center - viewPoint );
    }

    // Check bucal or facial direction
    auto viewPointProj = occlusal.project( viewPoint );
    auto originDir = viewPointProj - occlusal.project( center );
    float angle = angle_;

    const auto toLocalXf = jaw->worldXf().inverse();
    const auto& cameraPos = toLocalXf( viewer->viewport().getCameraPoint() );
    auto dirToCenter = center - viewPoint;
    auto occlusalNormal = viewPointProj - viewPoint;
    auto dirToCheck = dirToCenter.normalized() + occlusalNormal.normalized();

    if ( MR::rayMeshIntersect( mesh, { viewPoint, dirToCheck }, 0.001f ) ||
         MR::rayMeshIntersect( mesh, { viewPoint, dirToCenter }, 0.001f ) )
    {
        auto dir = viewPointProj - occlusal.project( cameraPos );
        float eyecos = MR::dot( originDir, dir.normalized() );

        if ( eyecos < 0 )
        {
            angle = MR::PI_F - angle_;
        }
    }

    auto targetDir = MR::Matrix3f::rotation( MR::cross( originDir, normal ), angle ) * originDir;

    const auto toGlobalXf = jaw->worldXf();
    sChangeCameraPos( viewer->viewport(), toGlobalXf( viewPoint ), toGlobalXf.linearOnly( targetDir ) );
}

void SegmentationPlugin::updateTeethFaces_()
{
    if ( oldMeshPtr_.get() == jawScan_->meshPtr() )
    {
        return;
    }
    GeometryDataUpdater::GeometryUpdaterData geometryUpdaterData{ oldMesh_, *jawScan_->meshPtr() };
    for ( auto mappedTooth : mappedBitSets_ )
    {
        GeometryDataUpdater::update( geometryUpdaterData, mappedTooth );
        mappedBitSets_[mappedTooth.id()] = mappedTooth;
    }
}

void SegmentationPlugin::commitSegmentation_( const bool switchJawAfterwards )
{
    MR::FilterHistoryByCondition(
        []( const std::shared_ptr<MR::HistoryAction>& action )
        {
            return bool( std::dynamic_pointer_cast<ChangePickedPointsActionSegmentation>( action ) ) ||
                bool( std::dynamic_pointer_cast<ToothChartActionSegmentation>( action ) );
        } );

    removeLabels_();
    updateTeethFaces_();
    separateTeeth_( switchJawAfterwards );
}

void SegmentationPlugin::separateTeeth_( const bool switchJawAfterwards )
{
    std::vector<Workflow::Segmentation::ToothContour> contours;
    contours.reserve( selections_.size() );
    for ( const Selection& selection : selections_ )
        contours.push_back( { selection.pickedPoints, selection.tid, selection.isOrderedCountour } );

    std::shared_ptr<SeparateTeethActionSegmentation> separateAction;
    const auto pairTurn = Workflow::Segmentation::separateTeeth(
        jawPair_, jawType_, mappedBitSets_, contours, params_.jawScanAutoCleanup,
        [this, &separateAction]()
        {
            separateAction = std::make_shared<SeparateTeethActionSegmentation>(
                *this, jawType_, jawPair_, params_.jawScanAutoCleanup );
            MR::AppendHistory( separateAction );
        } );
    if ( pairTurn && separateAction )
        separateAction->pairTurned( *pairTurn );

    if ( switchJawAfterwards )
        switchJawOrShowCrowns_();
}

void SegmentationPlugin::swapTeeth_( const ToothID& toothA, const ToothID& toothB )
{
    Logs::info( "Swap teeth" );
    std::swap( mappedBitSets_[toothA], mappedBitSets_[toothB] );
    for ( auto& tooth : toothOrder_ )
    {
        if ( tooth == toothA )
            tooth = toothB;
        else if ( tooth == toothB )
            tooth = toothA;
    }
    showLabels_();
}

void SegmentationPlugin::updateToothStatus_( ToothID toothId, ToothChartStatus status, ToothChartStatus oldStatus )
{
    Logs::info( "Update tooth {} status to {}", toothId.fdi(), magic_enum::enum_name( status ) );
    if ( params_.removeLastSegmentOnToothChartErase )
    {
        bool removeLastSegment = false;

        Selection lastSelection;
        int selectionIndex = currentSelectionIndex_;

        if ( toothId.jawType() == jawType_ )
        {
            if ( status == ToothChartStatus::NotExist )
            {
                if ( jawType_ == JawType::Upper )
                {
                    if ( jawPair_->getToothChart().count(
                             ToothChartStatus::Exist, DentalBitset::Presets::upperTeeth() ) < selections_.size() )
                    {
                        removeLastSegment = true;
                        lastSelection = selections_[selections_.size() - 1];
                    }
                }
                else if ( jawType_ == JawType::Lower )
                {
                    if ( jawPair_->getToothChart().count(
                             ToothChartStatus::Exist, DentalBitset::Presets::lowerTeeth() ) < selections_.size() )
                    {
                        removeLastSegment = true;
                        lastSelection = selections_[selections_.size() - 1];
                    }
                }
            }

            if ( removeLastSegment )
                removeLastSegment_();

            segmentsReady_ = false;

            checkAndEnumerateTeeth_();
        }

        if ( removeLastSegment )
            MR::AppendHistory<ToothChartLastSegmentActionSegmentation>(
                *this, toothId, status, oldStatus, selectionIndex, lastSelection );
        else
            MR::AppendHistory<ToothChartActionSegmentation>( *this, toothId, status, oldStatus );

        const int toothchartToothCount =
            jawPair_->getToothChart().count( ToothChartStatus::Exist, DentalBitset::Presets::jawTeeth( jawType_ ) );
        if ( toothchartToothCount == 0 && status == ToothChartStatus::NotExist )
        { // last tooth was removed
            handlePickPoint_ = false;
        }
        else if ( toothchartToothCount == 1 && status == ToothChartStatus::Exist )
        { // first tooth was added
            selections_.push_back( {} );
            currentSelectionIndex_ = 0;
            handlePickPoint_ = true;
        }
    }
    else
    {
        checkAndEnumerateTeeth_();
    }
}

void SegmentationPlugin::removeLastSegment_()
{
    mappedBitSets_.clear();
    selections_.pop_back();
    if ( currentSelectionIndex_ == selections_.size() )
    {
        --currentSelectionIndex_;

        updateSelection_();
    }

    visualizeSelection_();
    removeLabels_();
}

void SegmentationPlugin::updateSelection_( bool createNewFineTuneSelections )
{
    updateInProgress_ = true;
    if ( !fineTuneMode_ )
    {
        while ( pickPointManager_->getSurfaceContour( jawScan_ ).size() != 0 )
            pickPointManager_->removePoint( jawScan_, 0 );

        if ( ( currentSelectionIndex_ >= 0 ) && ( selections_.size() > currentSelectionIndex_ ) )
        {
            for ( auto point : selections_[currentSelectionIndex_].pickedPoints )
            {
                pickPointManager_->appendPoint( jawScan_, point );
            }
        }

        updateInProgress_ = false;

        if ( pickPointManager_->getSurfaceContour( jawScan_ ).size() > 1 )
        {
            if ( !this->fineTuneMode_ )
            {
                if ( !objPath_ )
                {
                    objPath_ = std::make_shared<MR::ObjectLines>();
                    objPath_->setName( "Path" );
                    objPath_->setLineWidth( 2.0f );
                    objPath_->setAncillary( true );
                    objPath_->setFrontColor( MR::Color::black(), false );
                    jawScan_->addChild( objPath_ );
                }

                updatePathPolyline_( true /*false*/ );
                checkAndEnumerateTeeth_();
            }
        }
        else
        {
            segmentsReady_ = allJawAIsegmented_();
            if ( !segmentsReady_ )
            {
                clearPath_();
                removeLabels_();
            }
        }
    }
    else
    {
        handlePickPoint_ = false;

        auto isValid = [this]( const MR::VisualObject* o, MR::ViewportMask ) -> bool
        {
            if ( !fineTuneMode_ )
                return false;

            if ( !jawPair_->getGlobalFacialDirection() || !jawPair_->getGlobalOcclusalDirection() )
                return false;

            return dynamic_cast<const MR::VisualObject*>( jawScan_.get() ) == o;
        };
        auto denyAllCallback = []( const std::shared_ptr<MR::VisualObject>&, int )
        {
            return false;
        };

        for ( size_t selectionIndex = 0; selectionIndex < selections_.size(); ++selectionIndex )
        {
            auto& selection = selections_[selectionIndex];
            if ( selection.pickedPoints.empty() )
                continue;

            MR::Color pointsAndPathColor = ( selectionIndex % 2 == 0 )
                ? MR::Color::red()
                : MR::Color( params_.alternateFineTunePointsAndPathColor );
            if ( !selection.pickPointManager || createNewFineTuneSelections )
            {
                auto onPointMoveStart = [selectionIndex, this]( const std::shared_ptr<MR::VisualObject>, int )
                {
                    currentSelectionIndex_ = (int)selectionIndex;
                    MR::AppendHistory<ChangePickedPointsActionSegmentation>(
                        *this, selections_, currentSelectionIndex_ );
                };

                auto onPointMove = [selectionIndex, this]( const std::shared_ptr<MR::VisualObject>, int )
                {
                    if ( currentSelectionIndex_ == (int)selectionIndex )
                    {
                        updatePathPolyline_( true, currentSelectionIndex_ );
                        visualizeSelection_();
                    }
                };

                auto onPointMoveFinish =
                    [selectionIndex, this]( const std::shared_ptr<MR::VisualObject>, int pointIndex )
                {
                    if ( currentSelectionIndex_ == (int)selectionIndex )
                    {
                        updateContour_( ActionType::Change, false, pointIndex );

                        auto& selection = selections_[selectionIndex];
                        if ( updateInProgress_ || pointIndex < 0 || pointIndex >= selection.pickedPoints.size() )
                        {
                            Logs::warn( "Adjusting point into contour failed, pointIndex: {}", pointIndex );
                            return;
                        }

                        fineTuneMovedContourPoint_ = sGetClosestContourPoint(
                            *jawScan_->meshPtr(), fineTuneMovedContourPoint_, selectedContour_ );

                        // update points and pickPointManager
                        selection.pickedPoints[pointIndex] =
                            MR::MeshTriPoint( jawScan_->meshPtr()->topology, fineTuneMovedContourPoint_ );

                        selection.pickPointManager->removePoint( jawScan_, pointIndex );
                        selection.pickPointManager->insertPoint(
                            jawScan_, pointIndex, selection.pickedPoints[pointIndex] );
                    }
                };

                selection.pickPointManager = std::make_shared<MR::PickPointManager>();
                selection.pickPointManager->params.onPointMoveStart = onPointMoveStart;
                selection.pickPointManager->params.onPointMove = onPointMove;
                selection.pickPointManager->params.onPointMoveFinish = onPointMoveFinish;
                selection.pickPointManager->params.pickPredicate = isValid;
                selection.pickPointManager->params.startDraggingJustAddedPoint = false;
                selection.pickPointManager->params.canAddPoint = denyAllCallback;
                selection.pickPointManager->params.canRemovePoint = denyAllCallback;

                selection.pickPointManager->params.historyNameSuffix = "(Segmentation Plugin)";
                selection.pickPointManager->params.surfacePointParams.radiusSizeType =
                    MR::SurfacePointWidget::Parameters::PointSizeType::Pixel;
                selection.pickPointManager->params.surfacePointParams.radius = params_.contourControlPointRadius * 1.5f;
                selection.pickPointManager->params.surfacePointParams.hoveredColor =
                    selection.pickPointManager->params.surfacePointParams.activeColor =
                        MR::Color( params_.activePointColorFineTune );
                selection.pickPointManager->params.ordinaryPointColor = pointsAndPathColor;
                selection.pickPointManager->params.lastPointColor = pointsAndPathColor;
                selection.pickPointManager->params.widgetDeletePointMod = GLFW_MOD_ALT;
                selection.pickPointManager->params.writeHistory = false;
            }
            selection.pickPointManager->clear();
            for ( int i = 0; i < selection.pickedPoints.size(); ++i )
            {
                selection.pickPointManager->appendPoint( jawScan_, selection.pickedPoints[i] );
                selection.pickPointManager->getPointWidget( jawScan_, i )->setHovered( false );
            }

            if ( selection.pickedPoints.size() > 1 )
            {
                selection.clearPath();
                selection.objPath = std::make_shared<MR::ObjectLines>();
                selection.objPath->setName( fmt::format( "Path {}", selectionIndex ) );
                selection.objPath->setLineWidth( 3.0f );
                selection.objPath->setAncillary( true );
                selection.objPath->setFrontColor( pointsAndPathColor, false );
                selection.objPath->setVisible( true );
                jawScan_->addChild( selection.objPath );

                updatePathPolyline_( true /*false*/, (int)selectionIndex );
            }
        }
        handlePickPoint_ = true;
    }

    bool allSegmented = true;
    for ( const auto& selection : selections_ )
    {
        if ( !selection.aiSegmented_ && selection.pickedPoints.size() <= 1 )
        {
            allSegmented = false;
            break;
        }
    }

    if ( allSegmented )
    {
        segmentsReady_ = true;
        checkAndEnumerateTeeth_();
    }
    else
    {
        segmentsReady_ = false;
        removeLabels_();
    }
    updateInProgress_ = false;
}

void SegmentationPlugin::unknownView_()
{
    CameraUtils::setFrontView( viewer->viewport().id );

    Visibility::hideAll( jawPair_ );
    Visibility::setGingivaScansVisible( true, jawPair_ );
    Visibility::setCrownsTreesVisible( true, jawPair_ );
    Visibility::setJawVisible( true, jawPair_, JawType::Upper );
    Visibility::setJawVisible( true, jawPair_, JawType::Lower );

    updateLabels_();
}

void SegmentationPlugin::showCrowns_()
{
    Visibility::hideAll( jawPair_ );
    Visibility::setGingivaScansVisible( true, jawPair_ );
    Visibility::setCrownsTreesVisible( true, jawPair_ );

    updateLabels_();
}

void SegmentationPlugin::showSegmentedJaw_()
{
    Visibility::hideAll( jawPair_ );
    Visibility::setJawsVisible( false, jawPair_ ); // requested jaw will be restored in CameraUtils.
    Visibility::setCrownsTreeVisible( true, jawPair_, jawType_ );
    Visibility::setGingivaScanVisible( true, jawPair_, jawType_ );

    if ( jawType_ == JawType::Upper )
    {
        CameraUtils::setBottomView( viewer->viewport().id );
    }
    else
    {
        CameraUtils::setTopView( viewer->viewport().id );
    }

    updateLabels_();
}

void SegmentationPlugin::setSelectionFromJaw_()
{
    const auto markedPoints = jawScan_->getTeethAreaPoints();
    if ( !markedPoints.empty() )
    {
        const auto [points, ids] = Utils::Container::splitVectorPairs( markedPoints );
        const auto& markedBitSets = jawScan_->getTeethArea();
        const auto isOrderedSelectionContours = jawScan_->getTeethAreaIsOrderedContours();
        selections_.clear();
        auto indexMap = sGetIndexMap( ids ); // map ids[i].index() -> i
        auto markedBitSetRange = jawType_ == JawType::Upper ? markedBitSets.range() : markedBitSets.rangeReversed();
        int i = 0;
        for ( const auto& markedBitSet : markedBitSetRange )
        {
            ToothID tid = markedBitSet.id();
            auto it = indexMap.find( tid.index() );
            auto mappedIndex = it != indexMap.end() ? it->second : i;
            selections_.push_back(
                Selection{
                    .pickedPoints = points[mappedIndex],
                    .markedBitSet = markedBitSet,
                    .tid = tid,
                    .isOrderedCountour = sGetOrDefault( isOrderedSelectionContours, mappedIndex ),
                    .aiSegmented_ = points[mappedIndex].empty() } );
            ++i;
        }

        updateSelection_();
        visualizeSelection_();
    }
}

void SegmentationPlugin::resegment_( JawType jawType )
{
    Logs::info( "Resegmenting {} jaw", toString( jawType ) );
    CaseValidation::deleteCrownsAndRelationObjects( jawPair_, jawType );

    // reset tooth chart
    auto& toothChart = jawPair_->getToothChartRef();
    for ( const auto& tid : DentalBitset::Presets::jawTeeth( jawType ) )
    {
        if ( toothChart.getStatus( tid ) != ToothChartStatus::Exist &&
             toothChart.getStatus( tid ) != ToothChartStatus::NotExist )
            toothChart.setStatus( tid, ToothChartStatus::Exist );
    }

    segmentationCloseHandled_ = false;
    constexpr bool needReset = false;
    switchJaw_( jawType, needReset );

    updateSelection_();
    visualizeSelection_();
}

DentalBitset SegmentationPlugin::getAvaliableIdsForSelection_( bool toothChartAvailableNumbersOnly /* = false*/ )
{
    const auto avaliableTeethIds =
        ( ( params_.allowDisabledTeethForManualNumeration ) && ( toothChartAvailableNumbersOnly == false ) )
        ? DentalBitset::Presets::jawTeeth( jawType_ )
        : jawPair_->getToothChart().teethWithStatus(
              ToothChartStatus::Exist, DentalBitset::Presets::jawTeeth( jawType_ ) );
    return avaliableTeethIds;
}

void SegmentationPlugin::setIdForSelection_( const size_t selectionIndex, const ToothID& tid )
{
    std::for_each(
        selections_.begin(), selections_.end(),
        [tid]( Selection& selection )
        {
            if ( selection.tid == tid )
            {
                selection.tid = {};
            }
        } );
    assert( selectionIndex < selections_.size() );
    selections_[selectionIndex].tid = tid;
    jawPair_->getToothChartRef().setStatus( tid, ToothChartStatus::Exist );
}

bool SegmentationPlugin::allJawAIsegmented_() const
{
    return !selections_.empty() &&
        std::all_of(
            selections_.begin(), selections_.end(), []( const auto& contour ) { return contour.aiSegmented_; } );
}

void SegmentationPlugin::autoAiSegmentation_()
{
    if ( !params_.autoAiSegmentationForCaseTypes ||
         std::find(
             params_.autoAiSegmentationForCaseTypes->begin(), params_.autoAiSegmentationForCaseTypes->end(),
             jawPair_->getCaseType() ) == params_.autoAiSegmentationForCaseTypes->end() ||
         isSegmentedAndHasCrown_( jawType_ ) )
        return;
    // the button would be disabled: no dialog for a step nobody asked for. The reason is translated, so not logged
    if ( !disableAISegmentationReason_().empty() )
    {
        Logs::info( "Automatic AI segmentation skipped: the AI segmentation button is disabled" );
        return;
    }
    startAiSegmentation_();
}

MR_REGISTER_RIBBON_ITEM( SegmentationPlugin )
