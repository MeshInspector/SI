#pragma once

#include "SmileBasePlugin.h"
#include "ToothBoneDistanceUtils.h"

#include "DataModel/JawType.h"
#include "DataModel/SkullBoneDecimation.h"

#include "MRMesh/MREnums.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRViewportProperty.h"
#include "MRPch/MRTBB.h"

#include <boost/signals2/connection.hpp>

#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <string>

namespace Coloring
{
class DistanceColorMap;
}

class RootProtrudeOutBoneWatcherPlugin : public SmileListenerPlugin<MR::PreDrawListener, MR::DrawListener>
{
public:
    enum class Mode
    {
        Protrusion, // highlight tooth faces that have crossed the cortical bone surface
        HeatMap // colorize the bone by signed distance to the nearest tooth
    };

    RootProtrudeOutBoneWatcherPlugin();
    virtual ~RootProtrudeOutBoneWatcherPlugin() noexcept;
    static RootProtrudeOutBoneWatcherPlugin* instance();
    bool hasProtrusion( const ToothID& toothId );

    COREPLUGINS_API Mode getMode() const { return mode_; }
    COREPLUGINS_API void setMode( Mode mode );

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void preDraw_() override;
    // Fires once per scene render; counts them and samples the triangles drawn, for the render statistics.
    virtual void draw_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    // suppress the empty dialog window outside dev mode
    virtual void drawDialog( ImGuiContext* ) override;
    virtual bool blocking() const override { return false; }
    virtual void visibilityOnEnable_() override {}
private:
    boost::signals2::connection dataConnection_;
    // Persistent subscription (lives while the plugin is disabled) that manages the cache lifecycle.
    boost::signals2::scoped_connection dataConnectionPersistent_;

    // Protrusion mode state
    DentalContainer<MR::FaceBitSet> initialPosCache_;
    DentalBitset hasProtrusionCache_;

    void rebuild_( const DataModel::SkullBone& bone, const DataModel::Tooth& tooth );
    void rebuild_( const DentalBitset& changedIds );

    void check_( const DataModel::SkullBone& bone, DataModel::Tooth& tooth );
    void check_( const DentalBitset& changedIds );

    void clear_();

    // HeatMap mode state
    struct HeatMapJawState
    {
        std::shared_ptr<DataModel::SkullBone> bone;
        // Last stage at which this jaw's colours can change; cache lookups above it clamp onto this stage.
        int lastChangeStage = 0;
        MR::ColoringType originalColoringType = MR::ColoringType::SolidColor;
        MR::VertColors originalVertColors;
        MR::ViewportProperty<uint8_t> originalGlobalAlpha;
        // Bone vertices considered in distance / coloring; the rest stay at the bone's front color.
        MR::VertBitSet activeVerts;
        // Per-tooth signed distance from this bone, indexed by bone vertex id.
        DentalContainer<MR::VertScalars> perToothDist;
        // Output color buffer; flushed to the bone in preDraw_ when colorsDirty is set.
        MR::VertColors colors;
        bool colorsDirty = false;
    };
    std::unordered_map<JawType, HeatMapJawState> heatMapBones_;
    std::shared_ptr<Coloring::DistanceColorMap> colorMap_;
    float paletteMinValue_ = 0.f;
    float paletteMaxValue_ = 0.f;
    float heatMapMargin_ = 5.f;
    HeatMap::Mode heatMapPaletteMode_ = HeatMap::Mode::Smooth;
    // Cached config snapshot; refreshed only at the start of onSmilePluginEnable_().
    ToothBoneDistance::PluginSettings heatMapSettings_;

    // Render-mode switches, seeded from the settings on enable and switchable from the dev dialog.
    bool opaqueBone_ = true;
    // Viewer-wide depth-peeling pass count to put back when the heat map goes off; -1 = never changed.
    int originalDepthPeelPasses_ = -1;

    // Bone decimation parameters, seeded from the settings on enable and edited in the dev dialog.
    DataModel::SkullBoneDecimationSettings boneDecimation_;
    // True from ordering a decimation until its meshes are applied; the cache is not filled meanwhile.
    bool boneDecimationRunning_ = false;
    // The user cancelled a decimation: the heat map keeps the heavy bone until the plugin is enabled again.
    bool boneDecimationCancelled_ = false;

    // Render statistics gathered while the heat map is shown; one log line per RenderStatsLogPeriodSec.
    struct RenderStats
    {
        std::chrono::steady_clock::time_point periodStart;
        int drawCalls = 0; // preDraw_ calls, including the force-redraw frames that are not swapped
        int sceneRenders = 0; // draw_ calls: frames in which the 3D scene was actually re-rendered
        size_t maxTriangles = 0; // GL triangles of one scene render, every pass included
        double drawTimeMsSum = 0;
    };
    RenderStats renderStats_;

    // Full-rebuild request flushed in preDraw_; atomic (set from the animation worker on AnimationDataChanged).
    std::atomic<bool> heatMapRecomputePending_ = false;
    // Teeth queued for incremental recompute in preDraw_; superseded by a full rebuild.
    DentalBitset heatMapDirtyTeeth_;
    // Stage to display from the last stage/animation event; atomic (worker thread), drives cache lookup on scrub.
    std::atomic_int heatMapDisplayStage_ = -1;
    // False after a cache apply: activeVerts/perToothDist are stale, so incremental must full-rebuild first.
    bool heatMapDistValid_ = false;

    // Per-(setup, jaw, stage) colour cache; filled in the background on multithread builds only.
    struct HeatMapCacheKey
    {
        std::string jawPairUid; // stable across setup deletion, unlike the jaw-pair index
        JawType jawType = JawType::Unknown;
        int stage = -1;
        bool operator==( const HeatMapCacheKey& o ) const
        {
            return jawPairUid == o.jawPairUid && jawType == o.jawType && stage == o.stage;
        }
    };
    struct HeatMapCacheKeyHash
    {
        size_t operator()( const HeatMapCacheKey& k ) const
        {
            return ( std::hash<std::string>()( k.jawPairUid ) * 1315423911u ) ^
                ( static_cast<size_t>( k.jawType ) * 2654435761u ) ^ std::hash<int>()( k.stage );
        }
    };
    std::unordered_map<HeatMapCacheKey, MR::VertColors, HeatMapCacheKeyHash> heatMapCache_;
    std::deque<std::string> heatMapSetupLru_; // cached setup UIDs, most-recently-used first
    std::mutex heatMapCacheMutex_;
    tbb::task_group heatMapBgTasks_;
    std::atomic<unsigned> heatMapFillGeneration_ = 0;

    Mode mode_ = Mode::Protrusion;

    bool enableProtrusionMode_();
    void disableProtrusionMode_();

    bool enableHeatMapMode_();
    void disableHeatMapMode_();

    // Sets every heat-map bone opaque or back to its own alpha, following opaqueBone_.
    void applyBoneAlpha_();
    // Sets the viewer-wide depth-peeling pass count for the duration of the heat map.
    void setDepthPeelPasses_( int passes );
    // Logs framebuffer, MSAA, transparency path and bone / teeth mesh sizes once, on enable.
    void logRenderSetup_() const;
    // Accumulates per-frame statistics and logs a summary line once per RenderStatsLogPeriodSec.
    void sampleRenderStats_();

    // True when a bone of the active setup is heavier than the decimation settings allow.
    bool anyActiveBoneNeedsDecimation_() const;
    // Orders the decimation of the active setup's bones, all or only the heavy ones; false when nothing was ordered.
    bool decimateBones_( bool onlyHeavyBones );
    // Puts the decimated meshes into the bones and rebuilds the heat map over them.
    void applyDecimatedBones_(
        const std::vector<std::shared_ptr<DataModel::SkullBone>>& bones,
        const std::vector<std::shared_ptr<MR::Mesh>>& meshes );

    // (Re)builds colorMap_ for the current heatMapPaletteMode_ and refreshes derived members
    // (paletteMinValue_, paletteMaxValue_, heatMapMargin_) from the cached settings.
    void rebuildPalette_();

    // Switches Sharp/Smooth palette preset; rebuilds the color map and re-colors the bone when active.
    void setHeatMapPaletteMode_( HeatMap::Mode mode );

    // Builds activeVerts: bone verts inside the union of teeth world bboxes expanded by the safety
    // margin. Vertices outside are skipped by subsequent findSignedDistances calls.
    void recomputeActiveVertsFor_( JawType jawType );

    // Recomputes the signed distance from one tooth to all activeVerts of the jaw's bone.
    void recomputeToothDistFor_( JawType jawType, const DataModel::Tooth& tooth );

    // Min-merges all cached per-tooth distances for the jaw, maps the result through colorMap_, and
    // marks the color buffer dirty (flushed to the bone in preDraw_). Verts beyond the palette
    // upper bound keep the bone's front color.
    void recomputeMinAndColorsFor_( JawType jawType );

    // Full rebuild: activeVerts + every tooth distance + colors. Used on CaseOpened / JawPairChanged / mode enable.
    void recomputeHeatMapAll_();
    // Incremental: only the listed teeth's distances are refreshed before color re-min.
    void recomputeHeatMapForChangedTeeth_( const DentalBitset& changedIds );

    // Starts / restarts the background TBB fill for the active setup (current stage first); config/single-thread gated.
    void startHeatMapBackgroundFill_();
    // Logs how a background fill ended and how big the cache is now; called from the fill's worker thread.
    void logHeatMapCacheFill_( bool cancelled, int computedCount, int alreadyCachedCount, double elapsedMs );
    // Cancels the background fill and joins its tasks. Safe to call repeatedly.
    void stopHeatMapBackgroundFill_();
    // Stops the fill and drops every cached entry (palette / geometry / case change).
    void clearHeatMapCache_();
    // Applies cached colours for the active setup at the given stage to all active jaw bones; false on any miss.
    bool tryApplyHeatMapFromCache_( int stage );
    // Warms the active setup's cache without enabling the visible mode (config-gated); runs while disabled.
    void prewarmActiveSetup_();
    // Drops the setup cache and refills it (fill when enabled, prewarm when off); no-op refill while editing.
    void refillActiveSetupCache_();
    // Marks a setup most-recently-used, then evicts setups beyond MaxCachedSetups (locks the cache).
    void reserveSetupInCache_( const std::string& setupUid );
    // Moves a setup to the front of the LRU list. Caller must hold heatMapCacheMutex_.
    void touchSetupLruLocked_( const std::string& setupUid );
};
