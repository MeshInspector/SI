#include "AnimationWidget.h"

#include "ColorGingiva.h"

#include "DataModelUtils/Gingiva.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Threading.h"

#include "MRViewer/MRCommandLoop.h"

namespace
{

struct AnimationParams
{
    float FullPlayingTime = 1.f; // 1 sec, full time on animation via all sstages
    int SleepMsec = 33; // ~30 fps, interval between run recalculate data
    MLHELPERS_REFLECTED( (FullPlayingTime)(SleepMsec) )
};

const AnimationParams& getAnimationParams()
{
    return MLHelpers::getConfig<AnimationParams, "technical.Animation">();
}

AnimationWidget* sInstance{ nullptr };

DentalContainer<MR::AffineXf3f> sCalcTeethXf(
    const float value, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& startTransforms, const DentalContainer<MR::AffineXf3f>& endTransforms )
{
    if ( value <= 0.0f )
        return startTransforms;

    if ( value >= 1.0f )
        return endTransforms;

    DentalContainer<MR::AffineXf3f> transforms;
    for ( const auto& it : startTransforms )
    {
        const auto id = it.id();
        if ( teeth.index()[id] )
        {
            if ( startTransforms[id] != endTransforms[id] )
                transforms[id] =
                    XfUtils::slerp( startTransforms[id], endTransforms[id], value, teeth[id]->getOrigin() );
            else
                transforms[id] = startTransforms[id];
        }
    }

    return transforms;
}

MR::AffineXf3f sCalcJawXf(
    const float value, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const MR::AffineXf3f& startTransform, const MR::AffineXf3f& endTransform )
{
    if ( value <= 0.0f )
        return startTransform;

    if ( value >= 1.0f )
        return endTransform;

    MR::AffineXf3f res;
    if ( startTransform != endTransform )
        res = MR::Quaternionf::slerp(
            startTransform, endTransform, value, DataModel::getJawOriginLocal( jawPair, jawType ) );
    else
        res = startTransform;

    return res;
}

} // namespace

AnimationWidget::AnimationWidget() : MR::ViewerPlugin()
{
    sInstance = this;
}

AnimationWidget::~AnimationWidget() noexcept
{
    sInstance = nullptr;
}

AnimationWidget* AnimationWidget::instance()
{
    return sInstance;
}

void AnimationWidget::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    MR::MultiListener<MR::PostDrawListener>::connect( viewer );
}

void AnimationWidget::shutdown()
{
    MR::MultiListener<MR::PostDrawListener>::disconnect();
}

void AnimationWidget::shareRealGingivaDeformers( std::shared_ptr<RealGingiva::PreparedDeformers> preparedDeformers )
{
    preparedRealGingivaDeformers_ = std::move( preparedDeformers );
}

void AnimationWidget::initData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ExactToothType toothType,
    MR::ViewportMask viewportMask, CallbackChangeTeethTransforms callbackTeethTransforms,
    CallbackChangeJawTransforms callbackChangeJawTransform, CallbackUseJawTransform useJawTransform )
{
    jawPair_ = jawPair;
    toothType_ = toothType;
    viewportMask_ = viewportMask;

    if ( callbackTeethTransforms )
        callbackTeethTransforms_ = callbackTeethTransforms;
    else
        callbackTeethTransforms_ = [this](
                                       const std::shared_ptr<DataModel::JawPair>& jawPair,
                                       const DentalContainer<MR::AffineXf3f>& teethTransforms, const int stageIdx )
        {
            // get teeth presented on stage
            const auto teeth = DataModel::getTeethPresented( jawPair, stageIdx, JawType::Unknown, toothType_ );
            for ( const std::shared_ptr<DataModel::Tooth>& tooth : teeth )
            {
                const auto tid = tooth->getToothID();
                if ( teethTransforms.index()[tid] && tooth->xf() != teethTransforms[tid] )
                    tooth->setXf( teethTransforms[tid] );
            }
        };

    if ( callbackChangeJawTransform )
        callbackJawTransform_ = callbackChangeJawTransform;
    else
        callbackJawTransform_ = []( const std::shared_ptr<DataModel::JawPair>& jawPair,
                                    const std::optional<MR::AffineXf3f>& jawUpperTransform,
                                    const std::optional<MR::AffineXf3f>& jawLowerTransform )
        {
            if ( jawUpperTransform )
            {
                if ( const auto jaw = DataModel::getJaw( jawPair, JawType::Upper ) )
                {
                    if ( jaw->xf() != *jawUpperTransform )
                        jaw->setXf( *jawUpperTransform );
                }
            }
            if ( jawLowerTransform )
            {
                if ( const auto jaw = DataModel::getJaw( jawPair, JawType::Lower ) )
                {
                    if ( jaw->xf() != *jawLowerTransform )
                        jaw->setXf( *jawLowerTransform );
                }
            }
        };
    if ( useJawTransform )
        useJawTransform_ = useJawTransform;
    else
        useJawTransform_ = [this]()
        {
            return jawPair_->isVirtualBiteJumpEnabled();
        };

    signal_ = Signal::None;
    initData_();
}

void AnimationWidget::resetData()
{
    // if async task is running set signal for reset data from postDraw_ after async task will be
    // completed
    if ( signalAsyncTaskIsRunning_ )
        signal_ = Signal::Reset;
    else
        resetData_();
}

void AnimationWidget::reinitData()
{
    // if async task is running set signal for initialize data from postDraw_ after async task will be
    // completed
    if ( signalAsyncTaskIsRunning_ )
        signal_ = Signal::Init;
    else
        initData_();
}

void AnimationWidget::postDraw_()
{
    if ( !isInitialized() )
        return;

    const auto timespanMs =
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::system_clock::now() - lastUpdatedTime_ )
            .count();

    // check if async task is running
    if ( signalAsyncTaskIsRunning_ )
    {
        Logs::trace( "Animation playing, async task is not completed, time from last call {}ms", timespanMs );
        return;
    }

    if ( signal_ == Signal::Init )
    {
        signal_ = Signal::None;
        initData_();
        return;
    }
    if ( signal_ == Signal::Reset )
    {
        signal_ = Signal::None;
        resetData_();
        return;
    }
    if ( signal_ == Signal::Stop )
    {
        signal_ = Signal::None;
        stop_();
        return;
    }
    if ( signal_ == Signal::SetPos )
    {
        signal_ = Signal::None;
        setPos_( posPending_ );
        lastUpdatedTime_ = std::chrono::system_clock::now();
        return;
    }
    if ( signal_ == Signal::Start )
    {
        signal_ = Signal::None;
        start_();
    }

    if ( !isPlaying_ )
        return;

    if ( timespanMs >= getAnimationParams().SleepMsec )
    {
        Logs::trace( "Animation playing, time from update to update: {}ms", timespanMs );

        lastUpdatedTime_ = std::chrono::system_clock::now();
        float pos = getPos() + getSpeed();
        if ( pos >= range_.second )
        {
            stop_();
            setPos_( activeStagePos_() );
            return;
        }
        else
            setPos_( pos, Threading::isMultiThread() ); // run async task in multithread
    }
}

bool AnimationWidget::isAnimatingActive() const
{
    if ( isInitialized() && ( isPlaying() || pos_ != activeStagePos_() ) )
        return true;
    return false;
}

void AnimationWidget::start()
{
    if ( !isInitialized() )
        return;

    // if async task is running set signal for start animation from postDraw_ after async task will be
    // completed
    if ( signalAsyncTaskIsRunning_ )
        signal_ = Signal::Start;
    else
        start_();
}

void AnimationWidget::stop()
{
    if ( !isInitialized() )
        return;

    // if async task is running set signal for stop animation from postDraw_ after async task will be
    // completed
    if ( signalAsyncTaskIsRunning_ )
        signal_ = Signal::Stop;
    else
        stop_();
}

void AnimationWidget::setPos( float pos )
{
    if ( !isInitialized() )
        return;

    if ( pos < range_.first )
        pos = range_.first;
    else if ( pos > range_.second )
        pos = range_.second;

    // if async task is running set signal for set pos animation from postDraw_ after async task will be
    // completed
    if ( signalAsyncTaskIsRunning_ )
    {
        posPending_ = pos;
        signal_ = Signal::SetPos;
    }
    else
    {
        setPos_( pos );
    }
}

int AnimationWidget::getStage() const
{
    return stageIndex_( pos_ );
}

void AnimationWidget::initData_()
{
    resetData_();

    jawPair_ = DataModel::getActiveJawPair();
    teethTransformsOnStages_.clear();
    jawUpperTransformsOnStages_.clear();
    jawLowerTransformsOnStages_.clear();

    const int initStageIdx = DataModel::StageController::instance().getInitial().index;
    const int finalStageIdx = DataModel::StageController::instance().getFinal().index;
    // AfterFinal: stages go without jump, it comes in segment of its own after final
    biteJumpKey_ = DataModel::hasBiteJumpStage( jawPair_ );
    range_.first = (float)initStageIdx;
    range_.second = (float)finalStageIdx + ( biteJumpKey_ ? 1.f : 0.f );

    const auto allTeethIds = DataModel::getTeethIds( jawPair_, JawType::Unknown, toothType_ );

    for ( int stageIdx = initStageIdx; stageIdx <= finalStageIdx; ++stageIdx )
    {
        DentalContainer<MR::AffineXf3f> transformsOnStage;
        for ( const auto tid : allTeethIds )
        {
            // animation only from initial to final for every tooth, if we want to support overcorrection in the feature
            // implement and use parameter for that mode
            const auto tooth = DataModel::getTooth( jawPair_, tid );
            if ( stageIdx >= tooth->getStages().getFinalStageIndex() )
                transformsOnStage[tid] = tooth->getStages().getFinalXf();
            else
                transformsOnStage[tid] = DataModel::calcToothStageTransform( jawPair_, tid, stageIdx );
        }
        teethTransformsOnStages_.push_back( transformsOnStage );

        jawUpperTransformsOnStages_.push_back(
            DataModel::getJawTransform( jawPair_, JawType::Upper, stageIdx, !biteJumpKey_ ) );
        jawLowerTransformsOnStages_.push_back(
            DataModel::getJawTransform( jawPair_, JawType::Lower, stageIdx, !biteJumpKey_ ) );
    }
    if ( biteJumpKey_ )
    {
        teethTransformsOnStages_.push_back( teethTransformsOnStages_.back() );
        jawUpperTransformsOnStages_.push_back(
            DataModel::getJawTransform( jawPair_, JawType::Upper, finalStageIdx, true ) );
        jawLowerTransformsOnStages_.push_back(
            DataModel::getJawTransform( jawPair_, JawType::Lower, finalStageIdx, true ) );
    }

    // set start pos on active stage
    pos_ = activeStagePos_();

    // set animation speed
    resetSpeed_();
}

void AnimationWidget::resetData_()
{
    stop_();

    if ( !isInitialized() )
        return;

    pos_ = activeStagePos_();

    teethTransformsOnStages_.clear();
    jawUpperTransformsOnStages_.clear();
    jawLowerTransformsOnStages_.clear();

    // send signal for actualize teeth xf and jaws xf on active stage
    // use current animation stage as old stage in eventData
    EventDataStageChanged eventData{ getStage() };
    DataModel::signal()( { Event::Type::StageChanged, &eventData } );
}

void AnimationWidget::resetSpeed_()
{
    const float fps = 1000.f / getAnimationParams().SleepMsec;
    const float frames = getFullPlayingTime() * fps;
    setSpeed( ( range_.second - range_.first ) / frames );
}

float AnimationWidget::getFullPlayingTime() const
{
    return fullPlayingTime_ ? fullPlayingTime_.value() : getAnimationParams().FullPlayingTime;
}

void AnimationWidget::setFullPlayingTime( const float sec )
{
    fullPlayingTime_ = sec;
    resetSpeed_();
}

void AnimationWidget::setPos_( const float pos, const bool async )
{
    if ( !isInitialized() )
        return;

    TaskParams params;
    params.stageIdxPrev = stageIndex_( pos_ );
    pos_ = pos;
    DataModel::signal()( { Event::Type::AnimationPosChanged } );

    params.stageIdx = stageIndex_( pos );
    // the frames in between pass too fast to remesh, and a played one is followed by the next at once
    params.remeshAllowed = !isPlaying_ && pos == std::floor( pos );
    const int key = std::min( int( teethTransformsOnStages_.size() ) - 2, params.stageIdx );
    const float step = ( pos_ - range_.first ) - (float)key;

    const auto allTeeth = DataModel::getTeeth( jawPair_, JawType::Unknown, toothType_ );
    const auto teethPresented = DataModel::getTeethPresented( jawPair_, params.stageIdx, JawType::Unknown, toothType_ );

    params.teethTransforms =
        sCalcTeethXf( step, teethPresented, teethTransformsOnStages_[key], teethTransformsOnStages_[key + 1] );

    for ( const std::shared_ptr<DataModel::Tooth>& tooth : allTeeth )
    {
        const auto tid = tooth->getToothID();
        if ( params.teethTransforms.index()[tid] )
        {
            if ( tooth->xf() != params.teethTransforms[tid] )
                params.changedTeethIds.insert( tid );
        }
        // tooth may be extracted on stage and pontic may be added/extracted on stage
        {
            const bool current = DataModel::isToothPresented( jawPair_, tid, params.stageIdxPrev );
            const bool set = DataModel::isToothPresented( jawPair_, tid, params.stageIdx );
            if ( current != set )
                params.changedTeethIds.insert( tid );
        }
    }

    if ( useJawTransform_() )
    {
        if ( const auto jawUpper = DataModel::getJaw( jawPair_, JawType::Upper ) )
        {
            params.jawUpperTransform = sCalcJawXf(
                step, jawPair_, JawType::Upper, jawUpperTransformsOnStages_[key],
                jawUpperTransformsOnStages_[key + 1] );

            if ( *params.jawUpperTransform == jawUpper->xf() )
                params.jawUpperTransform.reset(); // no need change xf
        }
        if ( const auto jawLower = DataModel::getJaw( jawPair_, JawType::Lower ) )
        {
            params.jawLowerTransform = sCalcJawXf(
                step, jawPair_, JawType::Lower, jawLowerTransformsOnStages_[key],
                jawLowerTransformsOnStages_[key + 1] );

            if ( *params.jawLowerTransform == jawLower->xf() )
                params.jawLowerTransform.reset(); // no need change xf
        }
    }

    if ( !params.changedTeethIds.empty() || params.jawUpperTransform || params.jawLowerTransform )
    {
        if ( async ) // run task in separate thread
        {
            playTask_.run( [this, params]() { process_( params, true ); } );
        }
        else
        {
            process_( params, false );
        }
    }
}

std::vector<GingivaData> AnimationWidget::generateGingivaData_( const TaskParams& params )
{
    const auto colorGumParams = Coloring::gingivaColoring();
    const auto teethPresentedOnStage =
        DataModel::getTeethPresented( jawPair_, params.stageIdx, JawType::Unknown, toothType_ );
    std::vector<GingivaData> gingivaDatas;
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( ( DataModel::getTeethIds( jawPair_, jawType, toothType_ ) & params.changedTeethIds ).empty() )
            continue;
        auto gingivaData = generateGingivaData(
            jawPair_, jawType, teethPresentedOnStage, params.teethTransforms, preparedRealGingivaDeformers_.get(),
            colorGumParams, params.remeshAllowed );
        if ( gingivaData )
            gingivaDatas.push_back( std::move( *gingivaData ) );
        else
            Logs::trace( "Animation: no gingiva of the {} jaw: {}", toString( jawType ), gingivaData.error() );
    }
    return gingivaDatas;
}

void AnimationWidget::process_( const TaskParams& params, const bool isAsyncTask )
{
    Logs::trace( "Animation start {}task", isAsyncTask ? "async " : "" );

    std::chrono::time_point<std::chrono::system_clock> startTime = std::chrono::system_clock::now();

    const auto task = [this]( const TaskParams& params )
    {
        const auto allTeeth = DataModel::getTeeth( jawPair_, JawType::Unknown, toothType_ );
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : allTeeth )
        {
            const auto tid = tooth->getToothID();
            // hide extracted teeth
            {
                const bool current = DataModel::isToothPresented( jawPair_, tid, params.stageIdxPrev );
                const bool set = DataModel::isToothPresented( jawPair_, tid, params.stageIdx );
                if ( current != set )
                    tooth->setVisible( set, viewportMask_ );
            }
        }
        callbackTeethTransforms_( jawPair_, params.teethTransforms, params.stageIdx );
        callbackJawTransform_( jawPair_, params.jawUpperTransform, params.jawLowerTransform );
    };

    if ( isAsyncTask )
    {
        signalAsyncTaskIsRunning_ = true;

        const auto gingivaDatas = std::make_shared<std::vector<GingivaData>>( generateGingivaData_( params ) );
        status_.ready_ = false;
        MR::CommandLoop::appendCommand(
            [this, task, params, gingivaDatas]
            {
                {
                    std::lock_guard<std::mutex> lock( status_.mutex_ );
                    Gingiva::apply( *gingivaDatas );

                    task( params );

                    status_.ready_ = true;
                }
                status_.cv_.notify_one();
            } );
        std::unique_lock<std::mutex> lock( status_.mutex_ );
        status_.cv_.wait( lock, [this] { return status_.ready_; } );
    }
    else
    {
        Gingiva::applyOnMainThread( generateGingivaData_( params ), Threading::MainThread::viewer() );
        task( params );
    }

    // if asynk task then send signal not from main thread, plugins should be ready for processing it from this thread
    // (for example using CommandLoop if they have data that need to add to scene or to data model from main thread)
    EventDataAnimation eventDataAnimation;
    eventDataAnimation.currentStage = params.stageIdx;
    if ( !params.changedTeethIds.empty() )
        eventDataAnimation.changedTeethIds = params.changedTeethIds;
    if ( params.jawUpperTransform )
        eventDataAnimation.jawXfChanged.insert( JawType::Upper );
    if ( params.jawLowerTransform )
        eventDataAnimation.jawXfChanged.insert( JawType::Lower );

    DataModel::signal()( { Event::Type::AnimationDataChanged, &eventDataAnimation } );

    if ( isAsyncTask )
        signalAsyncTaskIsRunning_ = false;

    Logs::trace(
        "Animation end {}task, time: {}ms", isAsyncTask ? "async " : "",
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::system_clock::now() - startTime ).count() );
}

void AnimationWidget::start_()
{
    stop_();

    if ( !isInitialized() )
        return;

    isPlaying_ = true;
    MR::getViewerInstance().isAnimating = true;
    animationFps_ = MR::getViewerInstance().animationMaxFps;
    MR::getViewerInstance().animationMaxFps = 120; // ~8 ms
    if ( pos_ >= range_.second )
        setPos_( range_.first );
}

void AnimationWidget::stop_()
{
    if ( isPlaying_ )
    {
        isPlaying_ = false;
        MR::getViewerInstance().isAnimating = false;
        MR::getViewerInstance().animationMaxFps = animationFps_;
    }
}

float AnimationWidget::activeStagePos_() const
{
    const float pos = (float)DataModel::getActiveStageIndex();
    // Standing on the bite jump stage is enough: it exists only while the jump is shown in AfterFinal
    return jawPair_ && jawPair_->isOnBiteJumpStage() ? pos + 1.f : pos;
}

int AnimationWidget::stageIndex_( const float pos ) const
{
    if ( pos < range_.first )
        return 0;

    // Bite jump segment after final stays on final stage: same teeth, same presence
    const float lastStage = range_.second - ( biteJumpKey_ ? 1.f : 0.f );
    if ( pos > lastStage )
        return (int)( lastStage - range_.first );

    return (int)floor( pos - range_.first );
}

MRVIEWER_PLUGIN_REGISTRATION( AnimationWidget );
