#include "DataModel/Attachment.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

namespace
{

std::shared_ptr<DataModel::Attachment> cubeAttachment()
{
    auto attachment = std::make_shared<DataModel::Attachment>();
    attachment->setMesh( std::make_shared<MR::Mesh>( MR::makeCube() ) );
    return attachment;
}

MR::AffineXf3f shifted( const float x )
{
    return MR::AffineXf3f::translation( { x, 0.f, 0.f } );
}

} // namespace

// xfFromShape is what a case stores and what loading puts the attachment back by, so a move has to reach it
TEST( SmileInspectorTests_Attachment, AMoveReachesWhatTheCaseStores )
{
    const auto attachment = cubeAttachment();
    attachment->setXf( shifted( 1.f ) );
    EXPECT_EQ( attachment->getXfFromShape(), shifted( 1.f ) );
}

// a cloned setup holds copies of its attachments; a copy that did not listen lost every move on save
TEST( SmileInspectorTests_Attachment, ACopyKeepsItsMovesAndLeavesTheOriginalAlone )
{
    const auto original = cubeAttachment();
    original->setXf( shifted( 1.f ) );

    for ( const auto& copy :
          { std::dynamic_pointer_cast<DataModel::Attachment>( original->shallowClone() ),
            std::dynamic_pointer_cast<DataModel::Attachment>( original->clone() ) } )
    {
        ASSERT_TRUE( copy );
        EXPECT_EQ( copy->getXfFromShape(), shifted( 1.f ) );

        copy->setXf( shifted( 2.f ) );
        EXPECT_EQ( copy->getXfFromShape(), shifted( 2.f ) );
        EXPECT_EQ( original->getXfFromShape(), shifted( 1.f ) );
    }
}

// undo and redo swap objects; each has to go on listening to itself, even once the other is gone
TEST( SmileInspectorTests_Attachment, SwappedAttachmentsListenToThemselves )
{
    const auto first = cubeAttachment();
    auto second = cubeAttachment();
    first->setXf( shifted( 1.f ) );
    second->setXf( shifted( 2.f ) );

    first->swap( *second );
    EXPECT_EQ( first->getXfFromShape(), shifted( 2.f ) );
    EXPECT_EQ( second->getXfFromShape(), shifted( 1.f ) );

    second.reset(); // its destructor disconnects the handle it holds, which must be its own
    first->setXf( shifted( 3.f ) );
    EXPECT_EQ( first->getXfFromShape(), shifted( 3.f ) );
}
