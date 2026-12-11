#include "TeethBBoxPlugin.h"

#include "MRMesh/MRCube.h"
#include "MRViewer/MRRibbonSchema.h"

bool TeethBBoxPlugin::onSmilePluginEnable_()
{
    const auto& jp = DataModel::getActiveJawPair();

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        // TODO: check parameter stageIdx INT_MAX
        const auto teeth = DataModel::getTeethIdsPresented( jp, INT_MAX, jawType );
        if ( teeth.empty() )
            continue;

        std::shared_ptr<MR::Object>& bboxParent = jawType == JawType::Upper ? bboxParentUpper_ : bboxParentLower_;
        bboxParent = std::make_shared<MR::Object>();
        const auto jaw = DataModel::getJaw( jp, jawType );
        jaw->addChild( bboxParent );
        bboxParent->setName( "Teeth BBoxes" );
        for ( const auto fdi : teeth )
        {
            if ( const auto tooth = DataModel::getTooth( jp, fdi ) )
            {
                const MR::AffineXf3f xf = tooth->xf();
                const MR::Box3f bbox = tooth->meshPtr()->computeBoundingBox( &xf );

                bboxes_[fdi] = std::make_shared<MR::Box3f>( bbox );
                std::shared_ptr<MR::ObjectMesh> oMesh = std::make_shared<MR::ObjectMesh>();
                oMesh->setMesh( std::make_shared<MR::Mesh>( MR::makeCube( bbox.max - bbox.min, bbox.min ) ) );
                oMesh->setVisualizeProperty( true, MR::MeshVisualizePropertyType::Edges, MR::ViewportMask::all() );
                oMesh->setEdgeWidth( 3.f );
                oMesh->setVisualizeProperty( false, MR::MeshVisualizePropertyType::Faces, MR::ViewportMask::all() );
                oMesh->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
                oMesh->setName( "fdi_" + std::to_string( fdi.fdi() ) );
                oMesh->setPickable( false, MR::ViewportMask::all() );
                oMesh->setEdgesColor( noIntersectionColor_ );
                oMesh->setXf( DataModel::getTooth( jp, fdi )->xf() );
                oMesh->setAncillary( true );
                bboxParent->addChild( oMesh );
                bboxMeshes_[fdi] = oMesh;

                teethXfConnections_.emplace_back( tooth->worldXfChangedSignal.connect(
                    [this, fdi]() { updateBBoxForFdi_( fdi ); }, boost::signals2::at_back ) );
            }
        }
    }

    if ( !bboxMeshes_.empty() )
    {
        updateBBoxForFdi_( ( *bboxMeshes_.begin() ).id() );
    }
    return true;
}

void TeethBBoxPlugin::updateBBoxForFdi_( const ToothID fdi )
{
    const auto jp = DataModel::getActiveJawPair();
    const auto tooth = DataModel::getTooth( jp, fdi );
    assert( tooth.operator bool() );

    const MR::AffineXf3f xf = tooth->xf();
    const MR::Box3f bbox = tooth->meshPtr()->computeBoundingBox( &xf );

    bboxMeshes_[fdi]->setMesh( std::make_shared<MR::Mesh>( MR::makeCube( bbox.size(), bbox.min ) ) );
    bboxes_[fdi] = std::make_shared<MR::Box3f>( bbox );

    for ( const auto& bboxA : bboxes_ )
    {
        bboxMeshes_[bboxA.id()]->setEdgesColor( noIntersectionColor_ );

        for ( const auto& bboxB : bboxes_ )
        {
            if ( *bboxA == *bboxB )
                continue;

            const bool res = ( *bboxA )->intersects( **bboxB ) || ( *bboxB )->intersects( **bboxA );
            if ( res )
            {
                bboxMeshes_[bboxA.id()]->setEdgesColor( intersectionColor_ );
                bboxMeshes_[bboxB.id()]->setEdgesColor( intersectionColor_ );
            }
        }
    }
}

bool TeethBBoxPlugin::onSmilePluginDisable_()
{
    if ( bboxParentUpper_ )
    {
        bboxParentUpper_->detachFromParent();
        bboxParentUpper_.reset();
    }
    if ( bboxParentLower_ )
    {
        bboxParentLower_->detachFromParent();
        bboxParentLower_.reset();
    }

    teethXfConnections_.clear();
    return true;
}

MR_REGISTER_RIBBON_ITEM( TeethBBoxPlugin )
