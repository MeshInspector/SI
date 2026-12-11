#include "AnimationPlugin.h"

#include "AppStatePlugin.h"
#include "MechanicalArticulator/VirtualBiteController.h"
#include "RealGingivaDeformPlugin.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "MRViewer/MRCommandLoop.h"

namespace
{

AnimationPlugin* sInstance{ nullptr };

} // namespace

AnimationPlugin::AnimationPlugin() : SmileBasePlugin( "Animation Player" )
{
    sInstance = this;
}

AnimationPlugin::~AnimationPlugin() noexcept
{
    sInstance = nullptr;
}

AnimationPlugin* AnimationPlugin::instance()
{
    return sInstance;
}

std::string AnimationPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();
    return {};
}

void AnimationPlugin::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    animationWidget_ = AnimationWidget::instance();
}

void AnimationPlugin::shutdown()
{}

bool AnimationPlugin::onSmilePluginEnable_()
{
    if ( !animationWidget_ )
        return false;

    constexpr DataModel::ExactToothType toothType = DataModel::ExactToothType::Any;
    const auto callbackTeethTransforms = []( const std::shared_ptr<DataModel::JawPair>& jawPair,
                                             const DentalContainer<MR::AffineXf3f>& teethTransforms,
                                             const int stageIdx )
    {
        AppState::changeTeethXfWithGroupingXfSignals(
            DataModel::getTeethPresented( jawPair, stageIdx, JawType::Unknown, toothType ), teethTransforms, false );
    };
    static const auto callbackJawTransform = []( const std::shared_ptr<DataModel::JawPair>& jawPair,
                                                 const std::optional<MR::AffineXf3f>& jawUpperTransform,
                                                 const std::optional<MR::AffineXf3f>& jawLowerTransform )
    {
        if ( jawUpperTransform )
            AppState::changeJawXf( DataModel::getJaw( jawPair, JawType::Upper ), *jawUpperTransform, false );
        if ( jawLowerTransform )
            AppState::changeJawXf( DataModel::getJaw( jawPair, JawType::Lower ), *jawLowerTransform, false );
    };
    static const auto useJawTransform = []()
    {
        return VirtualBiteController::instance().isVirtualBiteOn();
    };

    if ( const auto realGingivaDeformPlugin = RealGingivaDeformPlugin::instance() )
        animationWidget_->shareRealGingivaDeformers( realGingivaDeformPlugin->getPreparedDeformers() );
    animationWidget_->initData(
        DataModel::getActiveJawPair(), toothType, MR::ViewportMask::all(), callbackTeethTransforms,
        callbackJawTransform, useJawTransform );
    return true;
}

void AnimationPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( !animationWidget_ )
                return;

            if ( event.type() == Event::Type::CaseClosed )
            {
                enable( false );
            }
            if ( event.type() == Event::Type::StageChanged || event.type() == Event::Type::TeethStagingChanged ||
                 event.type() == Event::Type::PonticsStagingChanged || event.type() == Event::Type::JawPairChanged ||
                 event.type() == Event::Type::TeethStatusChanged || event.type() == Event::Type::TeethMeshChanged ||
                 event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::JawXfChanged ||
                 event.type() == Event::Type::VirtualBiteJumpOnOff )
            {
                if ( animationWidget_->isAnimatingActive() )
                {
                    animationWidget_->stop();
                    MR::CommandLoop::appendCommand(
                        [this]()
                        {
                            animationWidget_->resetData();
                            needUpdate_ = true;
                        } );
                }
                else
                    needUpdate_ = true;
            }
        } );
}

void AnimationPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool AnimationPlugin::onSmilePluginDisable_()
{
    // if async task is running set signal for reset data from postDraw_ after async task will be
    // completed
    if ( animationWidget_ )
        animationWidget_->resetData();

    return true;
}

bool AnimationPlugin::isAnimatingActive() const
{
    if ( isActive() && animationWidget_->isAnimatingActive() )
        return true;
    return false;
}

bool AnimationPlugin::isPlaying() const
{
    return animationWidget_ ? animationWidget_->isPlaying() : false;
}

void AnimationPlugin::start()
{
    if ( animationWidget_ )
    {
        if ( needUpdate_ )
        {
            animationWidget_->reinitData();
            needUpdate_ = false;
        }
        animationWidget_->start();
    }
}

void AnimationPlugin::stop()
{
    if ( animationWidget_ )
        animationWidget_->stop();
}

void AnimationPlugin::setPos( float pos )
{
    if ( animationWidget_ )
    {
        if ( needUpdate_ )
        {
            animationWidget_->reinitData();
            needUpdate_ = false;
        }
        animationWidget_->setPos( pos );
    }
}

float AnimationPlugin::getPos() const
{
    if ( animationWidget_ )
        return animationWidget_->getPos();
    return 0.f;
}

std::pair<float, float> AnimationPlugin::range() const
{
    if ( animationWidget_ )
        return animationWidget_->range();
    return { 0.f, 0.f };
}

MRVIEWER_PLUGIN_REGISTRATION( AnimationPlugin );
