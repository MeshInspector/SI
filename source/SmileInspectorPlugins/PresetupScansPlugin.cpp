#include "PresetupScansPlugin.h"

#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/OriginalScan.h"
#include "DataModel/SkullBone.h"

#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRCombinedHistoryAction.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonRegisterItem.h"
#include "MRViewer/MRViewerSignals.h"

#include <GLFW/glfw3.h>

namespace
{

PresetupScansPlugin* sInstance{ nullptr };

// we need to the same order for undo and redo actions
class CombinedHistoryActionXf : public MR::CombinedHistoryAction
{
public:
    CombinedHistoryActionXf( const std::string& name, const std::vector<std::shared_ptr<HistoryAction>>& actions )
      : MR::CombinedHistoryAction( name, actions )
    {}

    virtual void action( HistoryAction::Type type ) override
    {
        const auto& actions = getStack();
        if ( actions.empty() )
            return;
        for ( const auto& histAct : actions )
            if ( histAct )
                histAct->action( type );
    }
};

void saveTransformsToScans( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            const MR::AffineXf3f xfToApply = jawScan->xf();
            if ( xfToApply == MR::AffineXf3f{} )
                continue;

            jawScan->varMesh()->transform( xfToApply );
            jawScan->setXf( {} );
            jawScan->setDirtyFlags( MR::DIRTY_POSITION );

            if ( const auto originalScan = DataModel::getOriginalScan( jawPair, jawType ) )
                originalScan->addBakedXf( xfToApply );

            const auto bone = DataModel::getSkullBone( jawPair, jawType );
            const auto skull = DataModel::getCBCT( jawPair );
            if ( bone )
            {
                bone->varMesh()->transform( xfToApply );
                bone->setDirtyFlags( MR::DIRTY_POSITION );
            }
            if ( !DataModel::hasTeethOrCrowns( jawPair, jawType ) )
                DataModel::transformCTTeeth( jawPair, jawType, xfToApply );
            if ( skull ) // No not write anything if no CBCT
            {
                if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
                    jaw->setCbctTransform( jaw->getCbctTransform() * xfToApply.inverse() );
            }
        }
    }
}

} // namespace

PresetupScansPlugin::PresetupScansPlugin() : PluginParent( "Presetup Scans" )
{
    sInstance = this;
    MR::CommandLoop::appendCommand(
        [this]()
        {
            MR::getViewerInstance().signals().preDrawSignal.connect(
                [this]()
                {
                    if ( !isActive() && isAvailable() && PluginsManager::isNonBlockingPluginAvailable( this ).empty() )
                        PluginsManager::activatePlugin( this );
                    if ( isActive() && !isAvailable() )
                        enable( false );
                } );
        } );

    dataConnectionPersistent_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened )
            {
                if ( isAvailable() )
                    PluginsManager::activatePlugin( this );
            }
        } );
}

PresetupScansPlugin::~PresetupScansPlugin() noexcept
{
    sInstance = nullptr;
}

PresetupScansPlugin* PresetupScansPlugin::instance()
{
    return sInstance;
}

std::string PresetupScansPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( DataModel::getActiveJawPair()->getCaseType() == Utils::CaseType::Veneer )
        return _tr( "Not available for current case type" );

    if ( const auto checkJawScanExists = DataModel::checkJawScanExists( DataModel::getActiveJawPair() );
         !checkJawScanExists )
        return checkJawScanExists.error();

    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted() )
        return _tr( "Facial occlusal directions are already adjusted" );

    return {};
}

bool PresetupScansPlugin::onSmilePluginEnable_()
{
    jawPair_ = DataModel::getActiveJawPair();
    fakeJawPair_ = std::make_shared<MR::Object>();
    fakeJawPair_->setAncillary( true );
    DataModel::getActiveJawPair()->addChild( fakeJawPair_ );
    modeMoveBoth_ = false; // move upper and lower scans separately
    setupMRS_();
    return true;
}

bool PresetupScansPlugin::onSmilePluginDisable_()
{
    saveTransformsToScans( jawPair_ );

    moveObjectAction_.reset();
    resetMRS_();
    fakeJawPair_->detachFromParent();
    fakeJawPair_.reset();
    return true;
}

void PresetupScansPlugin::setupMRS_()
{
    // we allow MRS only for initial jaw scans
    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted() )
        return;

    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( !compassPlugin_ )
        return;

    ExperimentalCompassPlugin::SetupObject object;
    object.pick = [this]( const std::shared_ptr<MR::Object>& obj )
    {
        if ( std::dynamic_pointer_cast<DataModel::JawScan>( obj ) || ( obj && obj.get() == fakeJawPair_.get() ) )
        {
            return true;
        }
        return false;
    };
    object.getRealPickedObject = [this]( const std::shared_ptr<MR::VisualObject>& obj ) -> std::shared_ptr<MR::Object>
    {
        if ( const auto jawScan = std::dynamic_pointer_cast<DataModel::JawScan>( obj ) )
        {
            if ( modeMoveBoth_ )
                return fakeJawPair_;
            return obj;
        }
        return {};
    };
    object.setupCompassCallback = [this]( std::shared_ptr<MR::Object> obj, MR::Box3f& box, MR::AffineXf3f& controlsXf )
    {
        if ( !obj )
            return;

        const bool bothJaws = obj.get() == fakeJawPair_.get();
        if ( bothJaws )
        {
            const auto jawScanUpper = DataModel::getJawScan( jawPair_, JawType::Upper );
            const auto jawScanLower = DataModel::getJawScan( jawPair_, JawType::Lower );
            if ( jawScanUpper && jawScanLower )
            {
                box = jawScanUpper->getWorldBox();
                box.include( jawScanLower->getWorldBox() );
            }
            else if ( jawScanUpper )
                box = jawScanUpper->getWorldBox();
            else if ( jawScanLower )
                box = jawScanLower->getWorldBox();
        }
        else if ( auto jawScan = std::dynamic_pointer_cast<DataModel::JawScan>( obj ) )
        {
            box = jawScan->getWorldBox();
        }

        mrsControlsCenter_ = obj->worldXf().inverse()( box.center() );

        // compass controls always equal to global directions
        controlsXf = XfUtils::worldToBasis(
            -DataModel::getGlobalFacialDirection(), DataModel::getGlobalOcclusalDirection(),
            obj->worldXf()( mrsControlsCenter_ ) );

        MR::Vector3f size = box.size() * 0.75f;
        box.min = MR::Vector3f{} - size / 2.f;
        box.max = box.min + size;
    };
    // scaling follows the object capability (scans are not scalable)
    object.setupCompassScalingAllowedCallback = []( std::shared_ptr<MR::Object> obj )
    {
        const auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj );
        return dental && dental->allowsScalingXf();
    };
    object.historyEnabled = false;
    registeredCompassObject_ = compassPlugin_->registerObject( object );

    compassConnection_ = compassPlugin_->signal.connect(
        [this]( const CompassEvent& event )
        {
            const auto data = (const CompassEventData*)event.data();
            if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                return;

            const bool bothJaws = data->picked.obj.get() == fakeJawPair_.get();

            if ( event.type() == CompassEvent::Type::StartModify )
            {
                moveObjectAction_.reset();
                if ( bothJaws )
                {
                    const auto jawScanUpper = DataModel::getJawScan( jawPair_, JawType::Upper );
                    const auto jawScanLower = DataModel::getJawScan( jawPair_, JawType::Lower );
                    std::vector<std::shared_ptr<MR::HistoryAction>> historyActions;
                    if ( jawScanUpper )
                        historyActions.push_back( std::make_shared<MR::ChangeXfAction>( "Jaw xf", jawScanUpper ) );
                    if ( jawScanLower )
                        historyActions.push_back( std::make_shared<MR::ChangeXfAction>( "Jaw xf", jawScanLower ) );
                    historyActions.push_back( std::make_shared<MR::ChangeXfAction>( "Jaw xf", fakeJawPair_ ) );
                    moveObjectAction_ = std::make_shared<CombinedHistoryActionXf>( "Jaws xf", historyActions );
                }
                else if ( auto jawScan = std::dynamic_pointer_cast<DataModel::JawScan>( data->picked.obj ) )
                    moveObjectAction_ = std::make_shared<MR::ChangeXfAction>( "Jaw xf", jawScan );
            }
            else if ( event.type() == CompassEvent::Type::ProcessModify )
            {
                if ( moveObjectAction_ )
                {
                    MR::AppendHistory( moveObjectAction_ );
                    moveObjectAction_.reset();
                }
                if ( bothJaws )
                {
                    const auto dataProcess = (const CompassEventProcessModifyData*)event.data();
                    if ( const auto jawScanUpper = DataModel::getJawScan( jawPair_, JawType::Upper ) )
                        jawScanUpper->setWorldXf( dataProcess->addXf * jawScanUpper->worldXf() );
                    if ( const auto jawScanLower = DataModel::getJawScan( jawPair_, JawType::Lower ) )
                        jawScanLower->setWorldXf( dataProcess->addXf * jawScanLower->worldXf() );
                }
            }
            else if ( event.type() == CompassEvent::Type::EndModify )
            {
                // recalibrate the compass by setting the compass controls to match global directions
                const auto controlsXf = XfUtils::worldToBasis(
                    -DataModel::getGlobalFacialDirection(), DataModel::getGlobalOcclusalDirection(),
                    data->picked.obj->worldXf()( mrsControlsCenter_ ) );

                compassPlugin_->setControlsXf( controlsXf );
                moveObjectAction_.reset();
            }
        } );

    const auto enable = MLHelpers::getConfig<bool, "technical.PresetupScansPlugin.AutoEnableMRSOnStart">();
    if ( enable )
        PluginsManager::activatePlugin( compassPlugin_ );
    else
        compassPlugin_->enable( false );
}

void PresetupScansPlugin::resetMRS_()
{
    if ( !compassPlugin_ )
        return;

    compassConnection_.disconnect();
    compassPlugin_->unregisterObject( registeredCompassObject_ );
    if ( !compassPlugin_->isAvailable() )
        compassPlugin_->enable( false );
}

bool PresetupScansPlugin::onKeyDown_( int key, [[maybe_unused]] int modifier )
{
    if ( key == GLFW_KEY_SPACE )
    {
        modeMoveBoth_ = !modeMoveBoth_;
        if ( const auto mrsPlugin = ExperimentalCompassPlugin::instance() )
        {
            if ( mrsPlugin->getPickedObject() )
            {
                auto jawScan = DataModel::getJawScan( jawPair_, JawType::Upper );
                if ( !jawScan )
                    jawScan = DataModel::getJawScan( jawPair_, JawType::Lower );
                if ( jawScan )
                    mrsPlugin->pickObject( jawScan );
            }
        }
    }
    return false;
}

MR_REGISTER_RIBBON_ITEM( PresetupScansPlugin );
