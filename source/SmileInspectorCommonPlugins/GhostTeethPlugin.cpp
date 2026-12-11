#include "GhostTeethPlugin.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

GhostTeethPlugin* sInstance{ nullptr };

const MR::Color& getColor()
{
    return MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.GhostTooth">();
}

std::shared_ptr<MR::ObjectMesh> createGhostTooth( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    if ( !tooth )
        return {};

    std::shared_ptr<MR::ObjectMesh> newObject = std::make_shared<MR::ObjectMesh>();
    newObject->setAncillary( true );
    // do not use tooth->varMesh() here !!! that will be maked copy of tooth mesh if tooth mesh is shared by other
    // revisions insted we need to set shared model to newObject when we implemen it possibility
    newObject->setMesh( std::const_pointer_cast<MR::Mesh>( tooth->sharedMesh() ) );
    newObject->setXf( tooth->getStages().getInitialXf() );
    newObject->setPickable( false );
    newObject->setFrontColor( getColor(), false );
    return newObject;
}

} // namespace

GhostTeethPlugin::GhostTeethPlugin() : SmileBasePlugin( "Ghost Teeth" )
{
    sInstance = this;
    ghostTeethUpper_ = std::make_shared<MR::Object>();
    ghostTeethUpper_->setName( "GhostTeeth" );
    ghostTeethUpper_->setAncillary( true );
    ghostTeethLower_ = std::make_shared<MR::Object>();
    ghostTeethLower_->setName( "GhostTeeth" );
    ghostTeethLower_->setAncillary( true );
}

GhostTeethPlugin::~GhostTeethPlugin()
{
    sInstance = nullptr;
}

GhostTeethPlugin* GhostTeethPlugin::instance()
{
    return sInstance;
}

std::string GhostTeethPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    const auto caseType = DataModel::getActiveJawPair()->getCaseType();
    if ( caseType == Utils::CaseType::Veneer || caseType == Utils::CaseType::Retainer )
        return "Not available for current case type";

    return {};
}

bool GhostTeethPlugin::onSmilePluginEnable_()
{
    if ( !isAvailable() )
        return false;

    createData_();
    return true;
}

bool GhostTeethPlugin::onSmilePluginDisable_()
{
    deleteData_();
    return true;
}

void GhostTeethPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::JawPairChanged )
            {
                createData_();
                return;
            }
            if ( event.type() == Event::Type::TeethStagingChanged || event.type() == Event::Type::TeethMeshChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    updateData_( eventData->toothIds );
                }
                else
                    updateData_( DataModel::getTeethIds( jawPair_ ) );
            }
        } );
}

void GhostTeethPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void GhostTeethPlugin::createData_()
{
    deleteData_();

    jawPair_ = DataModel::getActiveJawPair();
    if ( const auto jawUpper = DataModel::getJaw( jawPair_, JawType::Upper ) )
        jawUpper->addChild( ghostTeethUpper_ );
    if ( const auto jawLower = DataModel::getJaw( jawPair_, JawType::Lower ) )
        jawLower->addChild( ghostTeethLower_ );

    updateData_( DataModel::getTeethIds( jawPair_ ) );
}

void GhostTeethPlugin::deleteData_()
{
    jawPair_.reset();
    ghostTeethUpper_->removeAllChildren();
    ghostTeethUpper_->detachFromParent();
    ghostTeethLower_->removeAllChildren();
    ghostTeethLower_->detachFromParent();
    ghostTeeth_.clear();
}

void GhostTeethPlugin::updateData_( const DentalBitset& changedIds )
{
    if ( changedIds.empty() )
    {
        return;
    }

    for ( const auto tid : changedIds )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair_, tid ) )
        {
            if ( !ghostTeeth_[tid] )
            {
                ghostTeeth_[tid] = createGhostTooth( tooth );
                if ( ghostTeethUpper_ && tooth->getToothID().jawType() == JawType::Upper )
                    ghostTeethUpper_->addChild( ghostTeeth_[tooth->getToothID()] );
                else if ( ghostTeethLower_ && tooth->getToothID().jawType() == JawType::Lower )
                    ghostTeethLower_->addChild( ghostTeeth_[tooth->getToothID()] );
            }
            else
            {
                ghostTeeth_[tid]->setXf( tooth->getStages().getInitialXf() );
                // do not use tooth->varMesh() here !!! that will be maked copy of tooth mesh if tooth mesh is shared by
                // other revisions insted we need to set shared model to ghostTeeth_[tid] when we implemen it
                // possibility
                ghostTeeth_[tid]->setMesh( std::const_pointer_cast<MR::Mesh>( tooth->sharedMesh() ) );
                ghostTeeth_[tid]->setDirtyFlags( MR::DIRTY_ALL );
            }
        }
    }
}

MR_REGISTER_RIBBON_ITEM( GhostTeethPlugin )
