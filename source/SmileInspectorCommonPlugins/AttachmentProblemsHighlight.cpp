#include "AttachmentProblemsHighlight.h"

#include "SmileInspectorBasicUtils/AttachmentsProblemsColoring.h"

#include "DataModel/Attachment.h"

#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRViewer/MRViewer.h"

#include <set>

namespace
{

MR::UndirectedEdgeBitSet sCreaseEdgesWithHysteresis(
    const MR::Mesh& mesh, const MR::Matrix3f& localLinearA, float strongDeg, float weakDeg, float minLength )
{
    const float toRad = MR::PI_F / 180.f;
    const auto& topology = mesh.topology;
    const auto strongEdges = MR::findCreaseEdges( topology, mesh.points, strongDeg * toRad );
    const auto weakEdges = MR::findCreaseEdges( topology, mesh.points, weakDeg * toRad );

    const auto components = MR::MeshComponents::getAllComponentsUndirectedEdges( mesh, weakEdges );
    MR::UndirectedEdgeBitSet result( topology.undirectedEdgeSize() );
    for ( const auto& component : components )
    {
        bool hasStrongEdge = false;
        float physicalLength = 0.f;
        for ( const MR::UndirectedEdgeId undirEdge : component )
        {
            if ( strongEdges.test( undirEdge ) )
                hasStrongEdge = true;
            physicalLength += ( localLinearA * mesh.edgeVector( MR::EdgeId( undirEdge ) ) ).length();
        }
        if ( hasStrongEdge && physicalLength >= minLength )
            result |= component;
    }
    return result;
}

MR::UndirectedEdgeBitSet sSilhouetteEdges(
    const MR::Mesh& mesh, const MR::AffineXf3f& meshToWorld, const MR::Viewport& mainViewport )
{
    const MR::FaceBitSet frontFaces = mainViewport.findCameraLookingFaces( mesh, meshToWorld );
    const auto boundaryLoops = MR::findLeftBoundary( mesh.topology, &frontFaces );
    MR::UndirectedEdgeBitSet silhouette( mesh.topology.undirectedEdgeSize() );
    for ( const auto& loop : boundaryLoops )
        for ( const MR::EdgeId edgeId : loop )
            silhouette.set( edgeId.undirected() );
    return silhouette;
}

AttachmentProblemsHighlight::Look sLookFromConfig()
{
    return magic_enum::enum_cast<AttachmentProblemsHighlight::Look>(
               MLHelpers::getConfig<std::string, "technical.Attachments.tooCloseHighlight">() )
        .value_or( AttachmentProblemsHighlight::Look::Off );
}

AttachmentProblemsHighlight::Visibility sVisibilityFromConfig()
{
    return magic_enum::enum_cast<AttachmentProblemsHighlight::Visibility>(
               MLHelpers::getConfig<std::string, "technical.Attachments.problemHighlightVisibility">() )
        .value_or( AttachmentProblemsHighlight::Visibility::WhileDialogOpen );
}

} // namespace

AttachmentProblemsHighlight& AttachmentProblemsHighlight::instance()
{
    static AttachmentProblemsHighlight highlight;
    return highlight;
}

AttachmentProblemsHighlight::AttachmentProblemsHighlight()
{
    configLook_ = sLookFromConfig();
    look_ = configLook_;
    configVisibility_ = sVisibilityFromConfig();
    visibility_ = configVisibility_;
}

void AttachmentProblemsHighlight::setLook( const Look look )
{
    if ( look_ == look )
        return;
    look_ = look;
    reapply_();
}

void AttachmentProblemsHighlight::setVisibility( const Visibility visibility )
{
    visibility_ = visibility;
}

void AttachmentProblemsHighlight::adoptConfigChanges()
{
    if ( const Look lookFromConfig = sLookFromConfig(); lookFromConfig != configLook_ )
    {
        configLook_ = lookFromConfig;
        setLook( lookFromConfig );
    }
    if ( const Visibility visibilityFromConfig = sVisibilityFromConfig(); visibilityFromConfig != configVisibility_ )
    {
        configVisibility_ = visibilityFromConfig;
        visibility_ = visibilityFromConfig;
    }
    if ( dialogOpen_ )
        return;
    if ( followedByScene() )
        refreshRequested_ = true;
    else
        clear();
}

void AttachmentProblemsHighlight::setDialogOpen( const bool open )
{
    dialogOpen_ = open;
    if ( open )
        return;
    // the problems the dialog left may be incomplete after its edits
    if ( followedByScene() )
        refreshRequested_ = true;
    else
        clear();
}

bool AttachmentProblemsHighlight::followedByScene() const
{
    return !dialogOpen_ && visibility_ == Visibility::Always && look_ != Look::Off;
}

bool AttachmentProblemsHighlight::takeRefreshRequest()
{
    return std::exchange( refreshRequested_, false );
}

void AttachmentProblemsHighlight::show(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<AttachmentsCorrectness::Problem>& problems )
{
    std::erase_if( outlineData_, []( const auto& entry ) { return entry.first.expired(); } );

    const auto previousJawPair = shownJawPair_.lock();
    if ( previousJawPair && previousJawPair != jawPair && !AttachmentsProblemsColoring::isEnabled() )
        AttachmentsProblemsColoring::paint( previousJawPair, {} );
    shownJawPair_ = jawPair;
    shownProblems_ = problems;

    std::set<std::shared_ptr<DataModel::Attachment>> withProblem;
    if ( look_ != Look::Off )
    {
        for ( const auto& problem : problems )
        {
            if ( const auto attachment = problem.attachment.lock() )
                withProblem.insert( attachment );
            if ( const auto otherAttachment = problem.otherAttachment.lock() )
                withProblem.insert( otherAttachment );
        }
    }

    for ( const auto& weakAttachment : outlinedAttachments_ )
        if ( const auto attachment = weakAttachment.lock() )
            if ( !withProblem.count( attachment ) )
                setOutline_( attachment, false );

    // the scene highlight of AppStatePlugin owns the fill when it is on
    if ( !AttachmentsProblemsColoring::isEnabled() )
        AttachmentsProblemsColoring::paint(
            jawPair, hasFill_() ? problems : std::vector<AttachmentsCorrectness::Problem>{} );

    for ( const auto& attachment : withProblem )
        setOutline_( attachment, hasOutline_() );

    outlinedAttachments_.assign( withProblem.begin(), withProblem.end() );
}

void AttachmentProblemsHighlight::clear()
{
    show( shownJawPair_.lock(), {} );
}

void AttachmentProblemsHighlight::updateOutlines()
{
    if ( !hasOutline_() || outlinedAttachments_.empty() )
        return;

    const auto& mainViewport = MR::Viewer::instanceRef().viewport_list[0];
    if ( !silhouetteStale_ && mainViewport.getParameters() == lastCameraParams_ )
        return;

    lastCameraParams_ = mainViewport.getParameters();
    silhouetteStale_ = false;
    for ( const auto& weakAttachment : outlinedAttachments_ )
        if ( const auto attachment = weakAttachment.lock() )
            if ( const auto it = outlineData_.find( weakAttachment ); it != outlineData_.end() )
                updateOutline_( attachment, it->second, mainViewport );
}

bool AttachmentProblemsHighlight::hasOutline_() const
{
    return look_ == Look::FillAndOutline || look_ == Look::OutlineOnly;
}

bool AttachmentProblemsHighlight::hasFill_() const
{
    return look_ == Look::FillAndOutline || look_ == Look::FillOnly;
}

void AttachmentProblemsHighlight::reapply_()
{
    if ( const auto jawPair = shownJawPair_.lock() )
        show( jawPair, shownProblems_ );
}

void AttachmentProblemsHighlight::updateOutline_(
    const std::shared_ptr<DataModel::Attachment>& attachment, OutlineData& data, const MR::Viewport& mainViewport )
{
    const auto* meshPtr = attachment->meshPtr();
    if ( !meshPtr )
        return;
    const MR::Matrix3f localLinearA = attachment->xf().A;
    if ( data.creaseStale || localLinearA != data.cachedLocalLinearA || meshPtr != data.cachedMeshPtr )
    {
        const float strongDeg = MLHelpers::getConfig<
            float, "technical.VisualProperties.ObjectsColors.AttachmentTooCloseOutlineCreaseAngle">();
        const float weakDeg = MLHelpers::getConfig<
            float, "technical.VisualProperties.ObjectsColors.AttachmentTooCloseOutlineCreaseWeakAngle">();
        const float minLength = MLHelpers::getConfig<
            float, "technical.VisualProperties.ObjectsColors.AttachmentTooCloseOutlineMinLength">();
        data.creaseEdges = sCreaseEdgesWithHysteresis( *meshPtr, localLinearA, strongDeg, weakDeg, minLength );
        data.cachedLocalLinearA = localLinearA;
        data.cachedMeshPtr = meshPtr;
        data.creaseStale = false;
    }
    auto silhouette = sSilhouetteEdges( *meshPtr, attachment->worldXf( mainViewport.id ), mainViewport );
    silhouette |= data.creaseEdges;
    attachment->selectEdges( silhouette );
}

void AttachmentProblemsHighlight::setOutline_( const std::shared_ptr<DataModel::Attachment>& attachment, bool on )
{
    if ( on )
    {
        const MR::Color outlineColor =
            MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.AttachmentTooCloseOutline">();
        const float outlineWidth =
            MLHelpers::getConfig<float, "technical.VisualProperties.ObjectsColors.AttachmentTooCloseOutlineWidth">();
        const auto& mainViewport = MR::Viewer::instanceRef().viewport_list[0];
        const MR::ViewportMask mainViewportMask( mainViewport.id );

        auto& outlineData = outlineData_[std::weak_ptr<DataModel::Attachment>( attachment )];
        if ( !outlineData.xfConnection.connected() )
        {
            outlineData.xfConnection =
                attachment->worldXfChangedSignal.connect( [this]() { silhouetteStale_ = true; } );
            outlineData.meshConnection = attachment->meshChangedSignal.connect(
                [this, &outlineData]( uint32_t )
                {
                    outlineData.creaseStale = true;
                    silhouetteStale_ = true;
                    if ( followedByScene() )
                        refreshRequested_ = true;
                } );
        }
        updateOutline_( attachment, outlineData, mainViewport );
        attachment->setSelectedEdgesColor( outlineColor );
        attachment->setEdgeWidth( outlineWidth );
        attachment->setVisualizeProperty( true, MR::MeshVisualizePropertyType::SelectedEdges, mainViewportMask );
        attachment->setVisualizeProperty(
            true, MR::MeshVisualizePropertyType::PolygonOffsetFromCamera, mainViewportMask );
        lastCameraParams_ = mainViewport.getParameters();
    }
    else
    {
        attachment->setVisualizeProperty(
            false, MR::MeshVisualizePropertyType::SelectedEdges, MR::ViewportMask::all() );
        attachment->setVisualizeProperty(
            false, MR::MeshVisualizePropertyType::PolygonOffsetFromCamera, MR::ViewportMask::all() );
        attachment->selectEdges( {} );
        outlineData_.erase( std::weak_ptr<DataModel::Attachment>( attachment ) );
    }
}
