#pragma once
#include "exports.h"

#include "DentalGeometry/RealGingiva/GingivaDeformers.h"

#include "MRPch/MRTBB.h"
#include "MRViewer/MRViewerPlugin.h"

struct GingivaData;

class AnimationWidget : public MR::ViewerPlugin, MR::MultiListener<MR::PostDrawListener>
{
public:
    using CallbackChangeTeethTransforms = std::function<void(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalContainer<MR::AffineXf3f>& teethTransforms,
        const int stageIdx )>;
    using CallbackChangeJawTransforms = std::function<void(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const std::optional<MR::AffineXf3f>& jawUpperTransform,
        const std::optional<MR::AffineXf3f>& jawLowerTransform )>;
    using CallbackUseJawTransform = std::function<bool()>;

    AnimationWidget();
    virtual ~AnimationWidget() noexcept;

    BASICUTILS_API static AnimationWidget* instance();

    BASICUTILS_API void initData(
        const std::shared_ptr<DataModel::JawPair>& jawPair,
        const DataModel::ExactToothType toothType = DataModel::ExactToothType::Any,
        const MR::ViewportMask viewportMask = MR::ViewportMask::all(),
        CallbackChangeTeethTransforms callbackTeethTransforms = nullptr, CallbackChangeJawTransforms = nullptr,
        CallbackUseJawTransform useJawTransform = nullptr );
    BASICUTILS_API void reinitData();
    // The real gingiva deformers another owner keeps prepared, used instead of preparing its own a second time.
    BASICUTILS_API void shareRealGingivaDeformers( std::shared_ptr<RealGingiva::PreparedDeformers> preparedDeformers );
    BASICUTILS_API void resetData();
    BASICUTILS_API void start();
    BASICUTILS_API void stop();

    // true if playing or pos is not on active stage
    BASICUTILS_API bool isAnimatingActive() const;
    BASICUTILS_API bool isPlaying() const { return isPlaying_; }
    BASICUTILS_API bool isInitialized() const { return !teethTransformsOnStages_.empty(); }

    BASICUTILS_API float getSpeed() const { return speed_; }
    BASICUTILS_API void setSpeed( const float speed ) { speed_ = speed; }

    BASICUTILS_API float getFullPlayingTime() const;
    BASICUTILS_API void setFullPlayingTime( const float sec );

    BASICUTILS_API float getPos() const { return pos_; }
    BASICUTILS_API void setPos( float pos );

    BASICUTILS_API int getStage() const;

    BASICUTILS_API std::pair<float, float> range() const { return range_; }
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    virtual void postDraw_() override;

    struct TaskParams
    {
        DentalBitset changedTeethIds;
        DentalContainer<MR::AffineXf3f> teethTransforms;
        std::optional<MR::AffineXf3f> jawUpperTransform;
        std::optional<MR::AffineXf3f> jawLowerTransform;
        int stageIdx;
        int stageIdxPrev;
        bool remeshAllowed = false; // the frame stands on a stage while nothing plays, so the gingiva is built in full
    };

    void initData_();
    void resetData_();
    void start_();
    void stop_();
    void setPos_( const float pos, const bool async = false );
    void process_( const TaskParams& params, const bool isAsyncTask );
    // the gingiva of each jaw whose teeth the frame moves, of the model the jaw is set to
    std::vector<GingivaData> generateGingivaData_( const TaskParams& params );
    void resetSpeed_();

    int stageIndex_( const float pos ) const;
    // Position of what is shown outside animation: active stage, or bite jump stage after final
    float activeStagePos_() const;

    enum class Signal
    {
        None,
        Init,
        Reset,
        Start,
        Stop,
        SetPos,
    };

    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::vector<DentalContainer<MR::AffineXf3f>> teethTransformsOnStages_;
    std::vector<MR::AffineXf3f> jawUpperTransformsOnStages_; // virtual bite jump
    std::vector<MR::AffineXf3f> jawLowerTransformsOnStages_; // virtual bite jump
    std::pair<float, float> range_; // stages range, with bite jump stage after final when there is
    bool biteJumpKey_ = false; // last key is bite jump stage: teeth of final, jaws with jump

    float pos_ = 0.f;
    float posPending_ = 0.f;
    float speed_ = 0.015f;
    std::optional<float> fullPlayingTime_; // sec
    int animationFps_ = 30;
    bool isPlaying_ = false;
    std::chrono::time_point<std::chrono::system_clock> lastUpdatedTime_;
    tbb::task_group playTask_; // async task
    std::atomic_bool signalAsyncTaskIsRunning_ = false; // true if async task is running
    Signal signal_ = Signal::None; // set signal for call corresponding animation functions from postDraw_

    struct Status
    {
        std::mutex mutex_;
        std::condition_variable cv_;
        bool ready_ = false;
    } status_;

    MR::ViewportMask viewportMask_;

    // set on intit data
    DataModel::ExactToothType toothType_ = DataModel::ExactToothType::Any;

    std::shared_ptr<RealGingiva::PreparedDeformers> preparedRealGingivaDeformers_ =
        std::make_shared<RealGingiva::PreparedDeformers>();

    CallbackChangeTeethTransforms callbackTeethTransforms_;
    CallbackChangeJawTransforms callbackJawTransform_;
    CallbackUseJawTransform useJawTransform_;
};
