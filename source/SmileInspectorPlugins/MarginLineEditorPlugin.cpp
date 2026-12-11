#include "MarginLineEditorPlugin.h"

#include "PointInterpolationWidgets.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DentalGeometry/TrimlineDentalUtils.h"

#include "DataModel/FakeGingiva.h"

#include "Geometry/MeshGeometryUtils.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRColor.h"
#include "MRMesh/MREdgePoint.h"
#include "MRMesh/MRHistoryAction.h"
#include "MRMesh/MRMarkedContour.h"
#include "MRMesh/MRMeshTriPoint.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSplineProject.h"
#include "MRMesh/MRViewportProperty.h"
#include "MRMesh/MRVisualObject.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRRibbonRegisterItem.h"

#include <algorithm>

namespace
{

MarginLineEditorPlugin* sInstance{ nullptr };

// Place key points along the boundary loop of the crown region, roughly one every stepMm millimeters.
std::vector<MR::MeshTriPoint> buildInitialKeyPoints( const MR::Mesh& mesh, const MR::FaceBitSet& crown, float stepMm )
{
    std::vector<MR::MeshTriPoint> keyPoints;
    const std::vector<MR::EdgeLoop> loops = MR::findLeftBoundary( mesh.topology, crown );
    if ( loops.empty() )
        return keyPoints;

    const MR::EdgeLoop* longest = nullptr;
    float longestLen = -1.f;
    for ( const auto& loop : loops )
    {
        float len = 0.f;
        for ( const auto e : loop )
            len += mesh.edgeLength( e.undirected() );
        if ( len > longestLen )
        {
            longestLen = len;
            longest = &loop;
        }
    }
    if ( !longest || longest->empty() )
        return keyPoints;

    const float step = std::max( stepMm, 0.1f );
    float acc = step; // force the first point at the loop start
    for ( const auto e : *longest )
    {
        if ( acc >= step )
        {
            keyPoints.emplace_back( MR::MeshEdgePoint( e, 0.f ) );
            acc = 0.f;
        }
        acc += mesh.edgeLength( e.undirected() );
    }

    // drop the last point if it almost coincides with the first, to avoid a sharp closing kink
    if ( keyPoints.size() >= 3 &&
         ( mesh.triPoint( keyPoints.front() ) - mesh.triPoint( keyPoints.back() ) ).length() < 0.5f * step )
        keyPoints.pop_back();

    return keyPoints;
}

// whether every contour point still references a valid face of the current mesh topology
bool contourFitsMesh( const MR::MeshTopology& topology, const std::vector<MR::MeshTriPoint>& contour )
{
    for ( const auto& mtp : contour )
    {
        if ( !mtp.e.valid() || !topology.hasEdge( mtp.e ) || !topology.hasFace( topology.left( mtp.e ) ) )
            return false;
    }
    return true;
}

// Undoable "edit margin line" step: swaps the tooth dental data (which carries crownFaces) with a
// backup, so undo/redo toggles between the original and the edited crown/root split.
class MarginLineHistoryAction : public MR::HistoryAction
{
public:
    MarginLineHistoryAction(
        std::string name, std::shared_ptr<DataModel::Tooth> tooth,
        std::shared_ptr<DataModel::DentalMeshObject::DentalData> backup )
      : name_( std::move( name ) ), tooth_( std::move( tooth ) ), backup_( std::move( backup ) )
    {}

    std::string name() const override { return name_; }

    void action( Type ) override
    {
        if ( !tooth_ || !backup_ )
            return;
        tooth_->swapDentalData( backup_ );
        EventDataTeethChanged eventData;
        eventData.toothIds.insert( tooth_->getToothID() );
        DataModel::signal()( { Event::Type::TeethCrownChanged, &eventData } );
    }

    [[nodiscard]] size_t heapBytes() const override { return 0; }
private:
    std::string name_;
    std::shared_ptr<DataModel::Tooth> tooth_;
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> backup_;
};

} // namespace

struct MarginLineEditorPlugin::ToothEditor
{
    std::shared_ptr<DataModel::Tooth> tooth;
    std::unique_ptr<IPointInterpolationWidget> widget;
    MR::FaceBitSet origCrown;
    MR::ColoringType origColoringType = MR::ColoringType::SolidColor;
    MR::FaceColors origFacesColorMap;
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> backupDentalData; // crown/root split before editing
    bool edited = false; // set when the user actually moved/added/removed a point
};

struct MarginLineEditorPlugin::GingivaState
{
    std::shared_ptr<MR::VisualObject> obj;
    MR::ViewportProperty<uint8_t> origAlpha;
    bool origPickable = true;
};

MarginLineEditorPlugin::MarginLineEditorPlugin() : SmileBasePlugin( "Margin Line Editor" )
{
    sInstance = this;
}

MarginLineEditorPlugin::~MarginLineEditorPlugin()
{
    sInstance = nullptr;
}

MarginLineEditorPlugin* MarginLineEditorPlugin::instance()
{
    return sInstance;
}

std::string MarginLineEditorPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto checkTeethExist = DataModel::checkTeethExists( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    return "";
}

bool MarginLineEditorPlugin::onSmilePluginEnable_()
{
    params_ = MLHelpers::getConfig<MarginLineEditorParams, "technical.MarginLineEditor">();

    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( DataModel::getActiveJawPair() ) )
    {
        if ( !tooth || !tooth->isVisible() )
            continue;
        const auto& crownFaces = tooth->getCrownFaces();
        if ( !crownFaces )
            continue;
        const MR::Mesh* const meshPtr = tooth->meshPtr();
        if ( !meshPtr )
            continue;

        // getCrownFaces() may contain stale face ids not present in the current mesh; validate it.
        const MR::FaceBitSet crown = *crownFaces & meshPtr->topology.getValidFaces();
        if ( !crown.any() )
            continue;

        std::vector<MR::MeshTriPoint> keyPoints = buildInitialKeyPoints( *meshPtr, crown, params_.keyPointStepMm );
        if ( keyPoints.size() < 3 )
            continue;

        auto editorPtr = std::make_unique<ToothEditor>();
        ToothEditor& editor = *editorPtr;
        editor.tooth = tooth;
        editor.origCrown = crown;
        editor.origColoringType = tooth->getColoringType();
        editor.origFacesColorMap = tooth->getFacesColorMap();
        editor.backupDentalData = tooth->cloneDentalData();
        if ( params_.useSpline )
            editor.widget = std::make_unique<SplineTrimlineWidget>();
        else
            editor.widget = std::make_unique<ContourWidget>();

        ToothEditor* rawEditor = editorPtr.get();
        const std::shared_ptr<MR::ObjectMesh> objMesh = tooth;
        editor.widget->start(
            objMesh, &keyPoints, false,
            [this, rawEditor]( bool changed ) { onContourChanged_( *rawEditor, changed ); } );
        editor.widget->close();
        recutAndHighlight_( editor );

        editors_.push_back( std::move( editorPtr ) );
    }

    if ( editors_.empty() )
        Logs::warn( "Margin Line Editor: no visible tooth with a crown region to edit." );

    applyGingivaTransparency_();

    active_ = true;
    return true;
}

void MarginLineEditorPlugin::onContourChanged_( ToothEditor& editor, bool changed )
{
    // react only to committed user edits (skip drag frames and setup/teardown)
    if ( !changed || !active_ || !editor.tooth )
        return;
    editor.edited = true;
    recutAndHighlight_( editor );

    // Rebuild the gingiva and other crown consumers live, on point release/add/delete.
    EventDataTeethChanged eventData;
    eventData.toothIds.insert( editor.tooth->getToothID() );
    DataModel::signal()( { Event::Type::TeethCrownChanged, &eventData } );
}

bool MarginLineEditorPlugin::onSmilePluginDisable_()
{
    active_ = false;

    for ( const auto& editorPtr : editors_ )
    {
        ToothEditor& editor = *editorPtr;
        if ( editor.widget )
            editor.widget->stop();
        if ( editor.tooth )
        {
            editor.tooth->setFacesColorMap( editor.origFacesColorMap );
            editor.tooth->setColoringType( editor.origColoringType );
        }
    }
    restoreGingiva_();

    // Commit each tooth: edited ones as an undoable step, untouched ones reverted (drop the initial recut).
    for ( const auto& editorPtr : editors_ )
    {
        ToothEditor& editor = *editorPtr;
        if ( !editor.tooth || !editor.backupDentalData )
            continue;
        if ( editor.edited )
            MR::AppendHistory<MarginLineHistoryAction>(
                std::string( "Edit margin line" ), editor.tooth, editor.backupDentalData );
        else
            editor.tooth->swapDentalData( editor.backupDentalData );
    }

    notifyCrownChanged_();
    editors_.clear();
    return true;
}

void MarginLineEditorPlugin::notifyCrownChanged_()
{
    EventDataTeethChanged eventData;
    for ( const auto& editorPtr : editors_ )
        if ( editorPtr->edited && editorPtr->tooth )
            eventData.toothIds.insert( editorPtr->tooth->getToothID() );

    if ( eventData.toothIds.empty() )
        return;

    // consumers recompute from the updated crownFaces when they receive this event
    DataModel::signal()( { Event::Type::TeethCrownChanged, &eventData } );
}

void MarginLineEditorPlugin::applyGingivaTransparency_()
{
    const uint8_t alpha = uint8_t( std::clamp( params_.gingivaOpacity, 0.f, 1.f ) * 255.f );

    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        std::shared_ptr<MR::VisualObject> gingivas[] = {
            DataModel::getFakeGingiva( jawPair, jawType ), DataModel::getGingiva( jawPair, jawType ) };
        for ( const auto& obj : gingivas )
        {
            // the fake gingiva may be returned by both getters; process each object once
            if ( !obj || std::ranges::any_of( gingivaStates_, [&]( const GingivaState& s ) { return s.obj == obj; } ) )
                continue;

            GingivaState state;
            state.obj = obj;
            state.origAlpha = obj->getGlobalAlphaForAllViewports();
            state.origPickable = obj->isPickable();
            obj->setGlobalAlpha( alpha );
            obj->setPickable( false );
            gingivaStates_.push_back( std::move( state ) );
        }
    }
}

void MarginLineEditorPlugin::restoreGingiva_()
{
    for ( const auto& state : gingivaStates_ )
        if ( state.obj )
        {
            state.obj->setGlobalAlphaForAllViewports( state.origAlpha );
            state.obj->setPickable( state.origPickable );
        }
    gingivaStates_.clear();
}

void MarginLineEditorPlugin::recutAndHighlight_( ToothEditor& editor )
{
    if ( !editor.tooth || !editor.widget )
        return;
    const MR::Mesh* const meshPtr = editor.tooth->meshPtr();
    if ( !meshPtr )
        return;
    const MR::Mesh& mesh = *meshPtr;

    std::vector<MR::MeshTriPoint> cutContour = editor.widget->get();
    if ( cutContour.size() < 3 )
        return;

    // skip while stale (e.g. mesh just changed by sculpting): projecting invalid points reads out of bounds
    if ( !contourFitsMesh( mesh.topology, cutContour ) )
        return;

    if ( params_.useSpline )
    {
        const MR::MarkedContour3f spline =
            TrimlineExportUtils::makeExportedTrimlineBySpline( cutContour, mesh, {}, false );
        std::vector<MR::MeshTriPoint> projected = MR::projectSplineAsMTP( mesh, spline );
        if ( projected.size() >= 3 )
            cutContour = std::move( projected );
    }

    // splitTrianglesByClosedTrimLine validates the contour itself and avoids building a discarded mesh
    MR::FaceBitSet insideFaces;
    [[maybe_unused]] const MR::Mesh splitMesh =
        GeometryUtils::splitTrianglesByClosedTrimLine( mesh, cutContour, &insideFaces );
    insideFaces &= mesh.topology.getValidFaces();
    if ( !insideFaces.any() )
        return; // could not split the tooth (e.g. self-intersections); keep the previous split

    // note: contour-crossing triangles go whole to the outside side, so the boundary may shift one ring
    MR::FaceBitSet outsideFaces = mesh.topology.getValidFaces() - insideFaces;

    // The closed contour splits the tooth in two; the crown is the side that overlaps the original crown region more.
    const bool insideIsCrown =
        ( insideFaces & editor.origCrown ).count() >= ( outsideFaces & editor.origCrown ).count();
    const MR::FaceBitSet& crownSide = insideIsCrown ? insideFaces : outsideFaces;
    const MR::FaceBitSet& rootSide = insideIsCrown ? outsideFaces : insideFaces;

    editor.tooth->setCrownFaces( crownSide );

    if ( !params_.highlightRoot )
        return;

    editor.tooth->setColoringType( MR::ColoringType::FacesColorMap );
    MR::FaceColors colorMap( mesh.topology.faceSize(), editor.tooth->getFrontColor( false ) );
    const MR::Color rootColor( params_.rootHighlightColor );
    for ( const auto f : rootSide )
        colorMap[f] = rootColor;
    editor.tooth->setFacesColorMap( std::move( colorMap ) );
}

MR_REGISTER_RIBBON_ITEM( MarginLineEditorPlugin )
