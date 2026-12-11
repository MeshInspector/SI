#include "AttachmentCollisionsPlugin.h"

#include "DataModel/Attachment.h"
#include "DataModel/DataModelUtils.h"

#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRRibbonRegisterItem.h"

// #pragma optimize( "", off )

namespace
{

AttachmentCollisionsPlugin* sInstance{ nullptr };

static std::shared_ptr<MR::ObjectLines> sMakeIntersectionContoursGfx( const MR::Contours3f& intersectionContours )
{
    std::shared_ptr<MR::ObjectLines> objLines;
    if ( !intersectionContours.empty() )
    {
        std::shared_ptr<MR::Polyline3> poly = std::make_shared<MR::Polyline3>( intersectionContours );
        objLines = std::make_shared<MR::ObjectLines>();
        objLines->setFrontColor( MR::Color::red(), false );
        objLines->setLineWidth( 5.f );
        objLines->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );

        objLines->setPolyline( std::move( poly ) );
    }

    return objLines;
}

} // namespace

AttachmentCollisionsPlugin::AttachmentCollisionsPlugin()
  : PluginParent( "Attachment Collision", WorkflowType::None, MR::StatePluginTabs::Mesh )
{
    sInstance = this;
}

AttachmentCollisionsPlugin::~AttachmentCollisionsPlugin()
{
    sInstance = nullptr;
}

AttachmentCollisionsPlugin* AttachmentCollisionsPlugin::instance()
{
    return sInstance;
}

AttachmentCollisionsPlugin::CollidePairs AttachmentCollisionsPlugin::collectAllCollidePairesToTest_() const
{
    CollidePairs collidePairs;
    const auto& jawPair = DataModel::getActiveJawPair();
    const int currentStage = DataModel::getActiveStageIndex();
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeethPresented( jawPair, currentStage ) )
    {
        ToothID id = tooth->getToothID();
        DataModel::getNeighborTeethIds( jawPair, id, currentStage, DataModel::OppositeNeighborsToInclude::Three );
        DentalBitset neighbourTeethIds =
            DataModel::getNeighborTeethIds( jawPair, id, currentStage, DataModel::OppositeNeighborsToInclude::Three );
        for ( auto neighbourId : neighbourTeethIds )
        {
            if ( DataModel::isToothPresented( jawPair, neighbourId, currentStage ) )
            {
                if ( auto neughbourTooth = DataModel::getTooth( jawPair, neighbourId ) )
                {
                    for ( auto& attachment : DataModel::getAttachments( tooth ) )
                    {
                        if ( attachment->isAvailableOnStage( currentStage ) )
                        {
                            for ( auto& attachmentOnNeighbour : DataModel::getAttachments( neughbourTooth ) )
                            {
                                if ( attachmentOnNeighbour->isAvailableOnStage( currentStage ) )
                                {
                                    collidePairs.attachmentsPairs.emplace( attachment, attachmentOnNeighbour );
                                }
                            }

                            collidePairs.attach2ToothPairs.emplace_back( attachment, neughbourTooth );
                        }
                    }
                }
            }
        }

        // all possible pairs of attachments on the same tooth
        const auto toothAttachments = DataModel::getAttachments( tooth );
        const auto itEnd = toothAttachments.end();
        for ( auto it1 = toothAttachments.begin(); it1 != itEnd; ++it1 )
        {
            auto it2 = std::next( it1 );
            while ( it2 != itEnd )
            {
                auto& attach1 = *it1;
                auto& attach2 = *it2;
                if ( attach1->isAvailableOnStage( currentStage ) && attach2->isAvailableOnStage( currentStage ) )
                {
                    collidePairs.attachmentsPairs.emplace( attach1, attach2 );
                }

                ++it2;
            }
        }
    }

    return collidePairs;
}

bool AttachmentCollisionsPlugin::onSmilePluginEnable_()
{
    CollidePairs collidePairs = collectAllCollidePairesToTest_();

    findCollisions_( collidePairs.attach2ToothPairs );
    findCollisions_( collidePairs.attachmentsPairs );

    return true;
}

bool AttachmentCollisionsPlugin::onSmilePluginDisable_()
{
    clearAllCollisionsGfx_();
    teethChangedBS_.clear();
    attachmentsChanged_.clear();
    return true;
}

void AttachmentCollisionsPlugin::preDraw_()
{
    const int currentStage = DataModel::getActiveStageIndex();

    // All potential collisions;
    CollidePairs collidePairsToUpdate = collectAllCollidePairesToTest_();

    // And keep only those to be updated
    std::erase_if(
        collidePairsToUpdate.attach2ToothPairs,
        [this]( const Attach2ToothCollidePair& pair ) -> bool
        {
            ToothID toothId = pair.tooth->getToothID();
            bool found = teethChangedBS_[toothId] ||
                std::find( attachmentsChanged_.begin(), attachmentsChanged_.end(), pair.attach ) !=
                    attachmentsChanged_.end();

            return !found;
        } );

    std::erase_if(
        collidePairsToUpdate.attachmentsPairs,
        [this]( const AttachUnorderedPair& pair ) -> bool
        {
            bool found = std::find( attachmentsChanged_.begin(), attachmentsChanged_.end(), pair.a ) !=
                    attachmentsChanged_.end() ||
                std::find( attachmentsChanged_.begin(), attachmentsChanged_.end(), pair.b ) !=
                    attachmentsChanged_.end();

            return !found;
        } );

    // erase gfx for deleted objects and gfx that is be updated
    for ( auto it = attach2AttachCollisionsGfx_.begin(); it != attach2AttachCollisionsGfx_.end(); )
    {
        auto& [collidePair, gfx] = *it;

        bool needErase = false;

        // any attachment in given pair removed from scene externally
        needErase = needErase || collidePair.a->parent() == nullptr;
        needErase = needErase || collidePair.b->parent() == nullptr;

        // range of attachment availability may have changed externally
        needErase = needErase || !collidePair.a->isAvailableOnStage( currentStage );
        needErase = needErase || !collidePair.b->isAvailableOnStage( currentStage );

        // It exists but we need to update it
        needErase = needErase ||
            std::find(
                std::begin( collidePairsToUpdate.attachmentsPairs ), std::end( collidePairsToUpdate.attachmentsPairs ),
                collidePair ) != std::end( collidePairsToUpdate.attachmentsPairs );

        if ( needErase )
        {
            gfx->detachFromParent();

            // erase and update iterator
            it = attach2AttachCollisionsGfx_.erase( it );
        }
        else
        {
            ++it;
        }
    }

    for ( auto it = attach2ToothCollisionsGfx_.begin(); it != attach2ToothCollisionsGfx_.end(); )
    {
        auto& [collidePair, gfx] = *it;

        bool needErase = false;

        // any attachment or tooth in given pair removed from scene externally
        needErase = needErase || collidePair.attach->parent() == nullptr;
        needErase = needErase || collidePair.tooth->parent() == nullptr;

        // range of attachment availability may have changed externally
        needErase = needErase || !collidePair.attach->isAvailableOnStage( currentStage );

        // It exists but we need to update it
        needErase = needErase ||
            std::find(
                std::begin( collidePairsToUpdate.attach2ToothPairs ),
                std::end( collidePairsToUpdate.attach2ToothPairs ),
                collidePair ) != std::end( collidePairsToUpdate.attach2ToothPairs );

        if ( needErase )
        {
            gfx->detachFromParent();

            // erase and update iterator
            it = attach2ToothCollisionsGfx_.erase( it );
        }
        else
        {
            ++it;
        }
    }

    // Now calculate all required collisions and add gfx
    findCollisions_( collidePairsToUpdate.attach2ToothPairs );
    findCollisions_( collidePairsToUpdate.attachmentsPairs );

    // changes applied - clear containers
    teethChangedBS_.clear();
    attachmentsChanged_.clear();

    updateCollisionsGfxVisibility_();
}

void AttachmentCollisionsPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::StageChanged || event.type() == Event::Type::JawXfChanged )
            {
                // All must be recalculated (not for JawXfChanged but probably not a big difference).
                clearAllCollisionsGfx_();
                CollidePairs collidePairs = collectAllCollidePairesToTest_();

                findCollisions_( collidePairs.attach2ToothPairs );
                findCollisions_( collidePairs.attachmentsPairs );
            }

            if ( event.type() == Event::Type::TeethMeshChanged )
            {
                std::cout << "Type " << (int)event.type() << std::endl;
                if ( const auto* data = reinterpret_cast<const EventDataTeethChanged*>( event.data() ) )
                {
                    // TODO: add |=
                    teethChangedBS_ = teethChangedBS_ | data->toothIds;
                }
            }

            if ( event.type() == Event::Type::TeethXfChanged )
            {
                std::cout << "Type " << (int)event.type() << std::endl;
                if ( const auto* data = reinterpret_cast<const EventDataTeethChanged*>( event.data() ) )
                {
                    // TODO: add |=
                    teethChangedBS_ = teethChangedBS_ | data->toothIds;

                    for ( auto id : data->toothIds )
                    {
                        if ( auto tooth = DataModel::getTooth( DataModel::getActiveJawPair(), id ) )
                        {
                            for ( auto attach : DataModel::getAttachments( tooth ) )
                            {
                                attachmentsChanged_.emplace_back( attach );
                            }
                        }
                    }
                }
            }

            if ( event.type() == Event::Type::AttachmentXfChanged )
            {
                if ( const auto* data = reinterpret_cast<const EventDataAttachmentXfChanged*>( event.data() ) )
                {
                    if ( data->attachment )
                    {
                        attachmentsChanged_.emplace_back( data->attachment );
                    }
                }
            }

            if ( event.type() == Event::Type::ObjectAdded )
            {
                if ( const auto eventData = reinterpret_cast<EventDataObjectAdded*>( event.data() ) )
                {
                    if ( auto attach = std::dynamic_pointer_cast<DataModel::Attachment>( eventData->object ) )
                    {
                        attachmentsChanged_.emplace_back( attach );
                    }
                }
            }

            if ( event.type() == Event::Type::ObjectRemoved )
            {
                // We anyway check detached attachments in predraw call
            }

            if ( event.type() == Event::Type::AttachmentAvailabilityRangeChanged )
            {
                if ( const auto eventData =
                         reinterpret_cast<EventDataAttachmentAvailbilityRangeChanged*>( event.data() ) )
                {
                    if ( eventData->attachment )
                    {
                        attachmentsChanged_.emplace_back( eventData->attachment );
                    }
                }
            }
        } );
}

void AttachmentCollisionsPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void AttachmentCollisionsPlugin::findCollisions_( const std::vector<Attach2ToothCollidePair> attach2ToothPairs )
{
    for ( auto& collidePair : attach2ToothPairs )
    {
        DataModel::Attachment& a = *collidePair.attach;
        DataModel::Tooth& b = *collidePair.tooth;

        const MR::Mesh& meshA = *a.meshPtr();
        const MR::Mesh& meshB = *b.meshPtr();

        MR::AffineXf3f worldXfA = a.worldXf();
        MR::AffineXf3f worldXfB = b.worldXf();
        MR::AffineXf3f rigidB2A = worldXfA.inverse() * worldXfB;

        attach2ToothCollisionsGfx_.erase( collidePair );

        MR::Contours3f intersectionContours = MR::findIntersectionContours( meshA, meshB, &rigidB2A );
        std::shared_ptr<MR::ObjectLines> objLines = sMakeIntersectionContoursGfx( intersectionContours );
        if ( objLines )
        {
            objLines->setWorldXf( worldXfA );
            MR::SceneRoot::get().addChild( objLines );
            attach2ToothCollisionsGfx_.emplace( collidePair, objLines );
        }
    }
}

void AttachmentCollisionsPlugin::findCollisions_( std::unordered_set<AttachUnorderedPair> attachmentsPairs )
{
    for ( auto& collidePair : attachmentsPairs )
    {
        DataModel::Attachment& a = *collidePair.a;
        DataModel::Attachment& b = *collidePair.b;

        const MR::Mesh& meshA = *a.meshPtr();
        const MR::Mesh& meshB = *b.meshPtr();

        MR::AffineXf3f worldXfA = a.worldXf();
        MR::AffineXf3f worldXfB = b.worldXf();
        MR::AffineXf3f rigidB2A = worldXfA.inverse() * worldXfB;

        attach2AttachCollisionsGfx_.erase( collidePair );

        MR::Contours3f intersectionContours = MR::findIntersectionContours( meshA, meshB, &rigidB2A );
        std::shared_ptr<MR::ObjectLines> objLines = sMakeIntersectionContoursGfx( intersectionContours );
        if ( objLines )
        {
            objLines->setWorldXf( worldXfA );
            MR::SceneRoot::get().addChild( objLines );
            attach2AttachCollisionsGfx_.emplace( collidePair, objLines );
        }
    }
}

void AttachmentCollisionsPlugin::clearAllCollisionsGfx_()
{
    for ( auto& [_, gfx] : attach2AttachCollisionsGfx_ )
    {
        gfx->detachFromParent();
    }

    attach2AttachCollisionsGfx_.clear();

    for ( auto& [_, gfx] : attach2ToothCollisionsGfx_ )
    {
        gfx->detachFromParent();
    }

    attach2ToothCollisionsGfx_.clear();
}

void AttachmentCollisionsPlugin::updateCollisionsGfxVisibility_()
{
    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        for ( auto& [collisionPair, gfx] : attach2AttachCollisionsGfx_ )
        {
            gfx->setGlobalVisibility(
                collisionPair.a->globalVisibility( viewport.id ) || collisionPair.b->globalVisibility( viewport.id ) );
        }

        for ( auto& [collisionPair, gfx] : attach2ToothCollisionsGfx_ )
        {
            gfx->setGlobalVisibility(
                collisionPair.attach->globalVisibility( viewport.id ) ||
                collisionPair.tooth->globalVisibility( viewport.id ) );
        }
    }
}

MR_REGISTER_RIBBON_ITEM( AttachmentCollisionsPlugin )
