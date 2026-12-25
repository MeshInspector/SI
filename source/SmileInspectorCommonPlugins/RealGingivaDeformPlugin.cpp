#include "RealGingivaDeformPlugin.h"

#include "DeveloperModePlugin.h"
#include "HistoryActions.h"
#include "SIUIElements.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/ColorGingiva.h"
#include "SmileInspectorBasicUtils/GingivaUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/Gingiva.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/Threading.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/RealGingiva.h"

#include "Utils/JsonReflections.h"

#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRI18n.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRViewer.h"

namespace
{

RealGingivaDeformPlugin* sInstance{ nullptr };

// a drag sends changes many times a second; this long without one, the gingiva is remeshed in full
constexpr auto cSettleDelay = std::chrono::milliseconds( 300 );

// in the order of the enum
const std::vector<std::string> cUnderToothFillNames{
    _t( "Moved with the teeth" ), _t( "Filled anew" ), _t( "Filled anew under missing teeth" ), _t( "Left open" ) };
const std::vector<std::string> cFillMetricNames{
    _t( "Circumscribed circles" ), _t( "Universal" ), _t( "Complex" ), _t( "Least dihedral angle" ) };

bool sDrawArapSettings( RealGingiva::DeformerParams& params )
{
    bool changed = MR::UI::slider<MR::NoUnit>( _tr( "ARAP rounds" ), params.arapRounds, 1, 10 );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "As rigid as possible: how many times a rotation is fitted to every vertex's neighbourhood and the "
             "positions it asks for are solved. More keeps more of the scan and costs time on every stage." ) );
    return changed;
}

bool sDrawCutFillSettings( RealGingiva::DeformerParams& params )
{
    static_assert(
        magic_enum::enum_count<RealGingiva::UnderToothFillMetric>() == 4, "name every metric, in enum order" );
    RealGingiva::CutFillParams& fill = params.cleanup.cutFill;
    bool changed = SI::UI::comboByEnum(
        ( s_tr( "Cut fill metric" ) + "##RealGingivaDeform" ).c_str(), &fill.metric, true,
        MR::Locale::translateAll( cFillMetricNames, MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN ) ) );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
        "How the hole of a cut is triangulated before it is split and relaxed. The rim of the cut never moves." ) );
    changed |= MR::UI::slider<MR::NoUnit>( _tr( "Cut fill edge, mm" ), fill.edgeLength, 0.2f, 3.f );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "The fill is split down to edges this long, or to the edge of the patches under the crowns for a cut "
             "mostly under a crown, if that is longer. From the second pass on, a fill is split only up to twice the "
             "faces its cut took." ) );
    changed |= SI::UI::checkbox( _tr( "Split the rim of the cut" ), &fill.splitsRim );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "The long edges of the rim are split too, where the face behind them is in the same zone or under a "
             "crown. The new vertices lie on the old edges, so the outline stays as it was." ) );
    changed |= SI::UI::checkbox( _tr( "Membrane over the cut" ), &fill.harmonic );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Pull a membrane over the hole before the fill is relaxed, instead of relaxing the triangulation as laid "
             "out. It is pulled even with no relax iterations." ) );
    changed |= MR::UI::slider<MR::NoUnit>( _tr( "Flip lift, edges" ), fill.flipDeviationFactor, 0.f, 1.f );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "An edge flip during the split may lift the fill by at most this many target edges." ) );
    changed |= MR::UI::slider<MR::NoUnit>( _tr( "Flip turn, deg" ), fill.flipAngleDeg, 0.f, 90.f );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "An edge flip during the split may turn the fill by at most this many degrees." ) );
    return changed;
}

bool sDrawUnderCrownSettings( RealGingiva::DeformerParams& params, const std::vector<std::string>& underToothFillNames )
{
    static_assert( magic_enum::enum_count<DataModel::UnderToothFill>() == 4, "name every fill, in enum order" );
    bool changed = SI::UI::checkbox( _tr( "Re-lay under the crowns" ), &params.relayUnderTooth );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "On every stage, lay each patch under a crown out again over its moved ring, so that a large move leaves "
             "no long triangles in it." ) );
    changed |= SI::UI::comboByEnum(
        ( s_tr( "Under the crowns" ) + "##RealGingivaDeform" ).c_str(), &params.underToothFill, true,
        underToothFillNames );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Moved with the teeth: the gingiva filled under each crown on the zero stage moves with it. Filled anew: "
             "on every stage it is dropped and the hole its moved margin leaves is filled again, as on the zero stage. "
             "Filled anew under missing teeth: only where the tooth is missing on the stage, the rest moves with the "
             "teeth. Left open: left out altogether, for debugging." ) );
    return changed;
}

bool sDrawCutOutSettings( RealGingiva::DeformerParams& params )
{
    bool changed = SI::UI::checkbox( _tr( "Refill stretched faces" ), &params.cleanup.refillLongEdges );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "On every stage, cut out the faces the deformation stretched far, as across a black triangle, and fill "
             "the hole anew." ) );
    if ( params.cleanup.refillLongEdges )
    {
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Stretch factor" ), params.cleanup.longEdgeFactor, 1.5f, 10.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "An edge longer than this many times both its zero-stage length and the mean edge of the collar "
                 "counts as stretched." ) );
    }
    changed |= SI::UI::checkbox( _tr( "Fix self-intersections" ), &params.cleanup.fixSelfIntersections );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "On every stage, cut out the faces the deformation made cross others and fill the hole anew. The scan's "
             "own self-intersections are left as scanned." ) );
    if ( params.cleanup.fixSelfIntersections )
    {
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Spike angle, deg" ), params.cleanup.spikeAngle, 0.f, 180.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Two faces of the gingiva around the teeth that turn further apart than this, where they did not "
                 "before the teeth moved, form a spike: both are cut out with the self-intersections and filled with "
                 "them at once. 0 - off." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Cleanup passes" ), params.cleanup.passes, 1, 6 );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "The most times a stage is cut and filled: a pass after the first runs only while the fill before "
                 "it still crosses the gingiva." ) );
        changed |= SI::UI::checkbox( _tr( "Leave those cuts open" ), &params.cleanup.leaveSelfIntersectionCutsOpen );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "For debugging: a cut made for a self-intersection stays a hole on screen instead of being filled "
                 "anew. What a stage bakes or exports is still filled." ) );
    }
    if ( !params.cleanup.refillLongEdges && !params.cleanup.fixSelfIntersections )
        return changed;
    changed |= MR::UI::slider<MR::NoUnit>( _tr( "Widen the cut, hops" ), params.cleanup.expandHops, 0, 6 );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How many rings of faces around a cut are taken out along with it before the hole is filled." ) );
    changed |= MR::UI::slider<MR::NoUnit>( _tr( "Cut thin strips, hops" ), params.cleanup.stripHops, 0, 6 );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "A strip of gingiva narrower than twice this many rings of faces, left between a cut and the edge of the "
             "deformed gingiva or another cut, is cut out with it: such a bridge is mostly twisted and would hold the "
             "fill to its shape. 0 - off." ) );
    if ( params.cleanup.stripHops > 0 )
    {
        changed |=
            SI::UI::checkbox( _tr( "Cut long strips at missing teeth" ), &params.cleanup.cutLongStripsAtMissingTeeth );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Next to a tooth the stage has not got, a thin strip is cut out however long it is. Elsewhere a strip "
                 "longer than the cuts it touches stays: it is a narrow stretch of the gingiva that holds the margin "
                 "line." ) );
    }
    return changed;
}

bool sDrawFillSettings( RealGingiva::DeformerParams& params )
{
    bool changed = false;
    if ( params.cleanup.refillLongEdges || params.cleanup.fixSelfIntersections )
        changed |= sDrawCutFillSettings( params );
    const bool fillsAnew = params.underToothFill == DataModel::UnderToothFill::FilledAnew ||
        params.underToothFill == DataModel::UnderToothFill::FilledAnewWhereMissing || params.cleanup.refillLongEdges ||
        params.cleanup.fixSelfIntersections;
    if ( fillsAnew )
    {
        changed |=
            MR::UI::slider<MR::NoUnit>( _tr( "Fill relax iterations" ), params.cleanup.refillRelaxIterations, 0, 50 );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How much a hole filled anew is smoothed: a cut, and a patch under a crown filled anew." ) );
    }
    else
        MR::UI::transparentTextWrapped( _tr( "Nothing is filled anew" ) );
    return changed;
}

bool sDrawUntangleSettings( RealGingiva::DeformerParams& params )
{
    bool changed = SI::UI::checkbox( _tr( "Untangle folds" ), &params.untangle.enabled );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "On every stage, re-solve where the deformation folded or stretched the gingiva, as where a space "
             "closes." ) );
    if ( params.untangle.enabled )
    {
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Fold angle, deg" ), params.untangle.maxTurnDeg, 20.f, 170.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "A face turned further than this from where it faced on the zero stage counts as folded." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Stretch limit" ), params.untangle.maxStretch, 1.5f, 10.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "An edge longer or shorter than this many times its zero-stage length counts as torn or crushed." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Widen, hops" ), params.untangle.expandHops, 0, 10 );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How many rings of faces around a fold are re-solved together with it." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Relax iterations" ), params.untangle.relaxIterations, 0, 30 );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Smoothing passes over the re-solved zone. 0 keeps what the re-solve gave." ) );
    }
    return changed;
}

bool sDrawRootClearanceSettings( RealGingiva::DeformerParams& params )
{
    bool changed = SI::UI::checkbox( _tr( "Keep off the roots" ), &params.rootClearance.enabled );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "On every stage, push the gingiva back out where a moved root came through it, and spread the push over "
             "the surface around." ) );
    if ( params.rootClearance.enabled )
    {
        changed |=
            MR::UI::slider<MR::NoUnit>( _tr( "Gingiva over a root, mm" ), params.rootClearance.minClearance, 0.f, 2.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How thin the gingiva over a root may get. Where the zero stage had it thinner, that is kept." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Margin taper, mm" ), params.rootClearance.marginTaper, 0.f, 3.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Along the surface from a crown margin, the clearance grows from nothing to the full one over this "
                 "distance, so that the collar keeps hugging the tooth. 0 asks the full clearance right at the "
                 "margin." ) );
        changed |=
            MR::UI::slider<MR::NoUnit>( _tr( "Spread radius, mm" ), params.rootClearance.spreadRadius, 0.f, 6.f );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How far along the surface a push fades out." ) );
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Push rounds" ), params.rootClearance.iterations, 0, 10 );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How many times the gingiva is pushed off the roots and the push spread. Each round costs time on "
                 "every stage." ) );
    }
    return changed;
}

bool sDrawBaseClearanceSettings( RealGingiva::DeformerParams& params )
{
    bool changed = SI::UI::checkbox( _tr( "Keep above the base" ), &params.baseClearance.enabled );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "On every stage, lift the gingiva and the wall the deformation carried under the base plane back above "
             "it, fade the lift out over the surface around and smooth the lifted part." ) );
    if ( params.baseClearance.enabled )
    {
        changed |=
            MR::UI::slider<MR::NoUnit>( _tr( "Height above the base, mm" ), params.baseClearance.clearance, 0.f, 0.1f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How far above the base plane a part that went under it is lifted, so that it makes no slivers "
                 "against the bottom." ) );
        changed |=
            MR::UI::slider<MR::NoUnit>( _tr( "Lift fade-out, mm" ), params.baseClearance.spreadRadius, 0.f, 5.f );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How far along the surface the lift fades out." ) );
        changed |= MR::UI::slider<MR::NoUnit>(
            _tr( "Lifted part relax iterations" ), params.baseClearance.smoothingIterations, 0, 50 );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Smoothing passes over the lifted part and its fade-out." ) );
    }
    return changed;
}

bool sDrawSocketSettings( RealGingiva::DeformerParams& params )
{
    bool changed = SI::UI::checkbox( _tr( "Smooth extraction sites" ), &params.sockets.enabled );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "On the stages a tooth is missing from, smooth the gingiva it left: its place under the crown, the collar "
             "around it and its half of each papilla. The half of a papilla next to a tooth still there keeps its "
             "shape." ) );
    if ( params.sockets.enabled )
    {
        changed |= MR::UI::slider<MR::NoUnit>( _tr( "Fade-in width, mm" ), params.sockets.blendWidth, 0.f, 3.f );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "How far from the gingiva that stays the smoothing grows from nothing to full." ) );
        changed |= MR::UI::slider<MR::NoUnit>(
            _tr( "Extraction site relax iterations" ), params.sockets.relaxIterations, 0, 50 );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Smoothing passes over an extraction site after it is pulled tight." ) );
        changed |= SI::UI::checkbox( _tr( "Smooth the cutting line" ), &params.sockets.smoothCutLine );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Let the smoothing of an extraction site cross the cutting line, so that the line is smoothed there "
                 "too; the wall is then laid anew under the smoothed line. The wall under a tooth still there is left "
                 "alone." ) );
        if ( params.sockets.smoothCutLine )
        {
            changed |= MR::UI::slider<MR::NoUnit>( _tr( "Down the wall, mm" ), params.sockets.wallReach, 0.f, 5.f );
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "How far down the wall the smoothing of an extraction site is free, which lets the cutting line "
                     "move with it; the wall itself is laid anew under the line." ) );
        }
    }
    return changed;
}

bool sDrawDeformationSettings( RealGingiva::DeformerParams& params )
{
    bool changed = SI::UI::checkbox( _tr( "Cutting line follows the teeth" ), &params.cutLineFollowsTeeth );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "The gingiva is solved down the wall to the base, which alone stands still, so the cutting line moves "
             "with the teeth. Off: the scan is solved alone, and its edge holds the cutting line in place." ) );
    changed |= sDrawArapSettings( params );
    changed |= MR::UI::slider<MR::NoUnit>( _tr( "Base smoothing, mm" ), params.baseSmoothingRadius, 0.f, 10.f );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How far along the base the pull of each tooth is blended, so that the base and the bottom move "
             "smoothly. 0 moves every point of the base by the teeth nearest to it." ) );
    MR::UI::transparentTextWrapped( _tr( "Applied to every stage once a control is released" ) );
    return changed;
}

bool sDrawPostProcessingSettings(
    RealGingiva::DeformerParams& params, const std::vector<std::string>& underToothFillNames )
{
    bool changed = sDrawUnderCrownSettings( params, underToothFillNames );
    changed |= sDrawUntangleSettings( params );
    changed |= sDrawRootClearanceSettings( params );
    changed |= sDrawBaseClearanceSettings( params );
    changed |= sDrawSocketSettings( params );
    MR::UI::transparentTextWrapped( _tr( "Applied to every stage once a control is released" ) );
    return changed;
}

bool sDrawCleanupSettings( RealGingiva::DeformerParams& params )
{
    SI::UI::sectionHeaderInline( _tr( "What is cut out" ) );
    bool changed = sDrawCutOutSettings( params );
    SI::UI::sectionHeaderInline( _tr( "How a cut is filled" ) );
    changed |= sDrawFillSettings( params );
    MR::UI::transparentTextWrapped( _tr( "Applied to every stage once a control is released" ) );
    return changed;
}

// puts into target the members edited differs from shown in, the others of target staying its own
void sCopyEditedMembers( Json::Value& target, const Json::Value& shown, const Json::Value& edited )
{
    if ( !edited.isObject() )
    {
        if ( edited != shown )
            target = edited;
        return;
    }
    for ( const auto& name : edited.getMemberNames() )
        sCopyEditedMembers( target[name], shown[name], edited[name] );
}

} // namespace

struct RealGingivaDeformPlugin::JawGingiva
{
    JawType jawType = JawType::Upper;
    DentalContainer<MR::AffineXf3f> teethTransforms;
    MR::Expected<GingivaData> gingivaData;
};

struct RealGingivaDeformPlugin::SettleTask
{
    uint64_t deformGeneration = 0;
    bool colorize = false;
    ColorGumParams colorGumParams;
    DentalBitset teeth;
    // set once the result is bound to be dropped; the remesh stops before its next cleanup pass
    std::atomic<bool> cancelled = false;
    std::vector<RealGingivaDataSource> sources;
    // written by the worker, read on the main thread once the task has ended
    std::vector<JawGingiva> jawGingivas;
};

RealGingivaDeformPlugin::RealGingivaDeformPlugin() : PluginParent( "Real Gingiva Deform Plugin" )
{
    sInstance = this;
}

RealGingivaDeformPlugin::~RealGingivaDeformPlugin() noexcept
{
    if ( settleTaskInFlight_ )
        settleTaskInFlight_->cancelled = true;
    waitSettleTaskGroup_();
    // its command may never run now, and what it holds has to die on this thread
    if ( settleTaskInFlight_ )
    {
        settleTaskInFlight_->sources.clear();
        settleTaskInFlight_->jawGingivas.clear();
    }
    sInstance = nullptr;
}

RealGingivaDeformPlugin* RealGingivaDeformPlugin::instance()
{
    return sInstance;
}

void RealGingivaDeformPlugin::flushPendingUpdatesNow()
{
    if ( !jawPair_ )
        return;
    waitSettleTask_();
    const DentalBitset teethToUpdate = teethToUpdate_ | teethToSettle_;
    if ( teethToUpdate.empty() )
        return;
    teethToUpdate_.clear();
    teethToSettle_.clear();
    updateGingiva_( teethToUpdate, true );
}

void RealGingivaDeformPlugin::setEditedDeformerParams(
    const RealGingiva::DeformerParams& shown, const RealGingiva::DeformerParams& edited )
{
    const auto jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;
    const Json::Value shownJson = MLHelpers::JsonReflection::serializeObject( shown );
    const Json::Value editedJson = MLHelpers::JsonReflection::serializeObject( edited );
    // each jaw fires RealGingivaChanged, which deforms it anew with the new tuning
    MR::ScopeHistory scope( _t( "Tune the real gingiva" ) );
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
        if ( !realGingiva )
            continue;
        Json::Value jawJson = MLHelpers::JsonReflection::serializeObject( realGingiva->getDeformerParams() );
        sCopyEditedMembers( jawJson, shownJson, editedJson );
        SI::HistoryActions::setRealGingivaDeformerParamsWithHistory(
            jawPair, jawType, MLHelpers::JsonReflection::deserializeObject<RealGingiva::DeformerParams>( jawJson ),
            _t( "Tune the real gingiva" ) );
    }
}

RealGingiva::DeformerParams RealGingivaDeformPlugin::getDeformerParams() const
{
    const auto jawPair = DataModel::getActiveJawPair();
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
        if ( const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType ) )
            return realGingiva->getDeformerParams();
    return RealGingiva::loadDeformerParams();
}

void RealGingivaDeformPlugin::drawDeformationParams()
{
    syncEditedDeformerParams_();
    SI::UI::sectionHeaderInline( _tr( "Real gingiva deformation" ) );
    deformerParamsEdited_ |= sDrawDeformationSettings( editedDeformerParams_ );
}

void RealGingivaDeformPlugin::drawPostProcessingParams()
{
    syncEditedDeformerParams_();
    SI::UI::sectionHeaderInline( _tr( "Real gingiva post-processing" ) );
    const std::vector<std::string> underToothFillNames =
        MR::Locale::translateAll( cUnderToothFillNames, MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN ) );
    deformerParamsEdited_ |= sDrawPostProcessingSettings( editedDeformerParams_, underToothFillNames );
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        SI::UI::sectionHeaderInline( _tr( "Gingiva regions" ) );
        regionsView_.drawUI();
    }
}

void RealGingivaDeformPlugin::drawCleanupParams()
{
    syncEditedDeformerParams_();
    SI::UI::sectionHeaderInline( _tr( "Real gingiva cleanup" ) );
    deformerParamsEdited_ |= sDrawCleanupSettings( editedDeformerParams_ );
}

void RealGingivaDeformPlugin::applyEditedDeformerParams_()
{
    deformerParamsEdited_ = false;
    setEditedDeformerParams( shownDeformerParams_, editedDeformerParams_ );
}

void RealGingivaDeformPlugin::syncEditedDeformerParams_()
{
    if ( deformerParamsEdited_ )
        return;
    shownDeformerParams_ = getDeformerParams();
    editedDeformerParams_ = shownDeformerParams_;
}

std::string RealGingivaDeformPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( DataModel::getLibraryFromScene() )
        return s_tr( "No gingiva needed for a library" );

    const auto& jawPair = DataModel::getActiveJawPair();
    const std::vector<JawType> jawTypes =
        DataModel::getJawTypesWithGingivaType( jawPair, DataModel::GingivaType::RealGingiva );
    if ( jawTypes.empty() )
        return s_tr( "No jaw is set to the real gingiva" );
    if ( std::ranges::none_of(
             jawTypes,
             [&jawPair]( const JawType jawType ) { return DataModel::hasZeroStageGingiva( jawPair, jawType ); } ) )
        return s_tr( "The real gingiva is not built yet" );
    return "";
}

bool RealGingivaDeformPlugin::onSmilePluginEnable_()
{
    jawPair_ = DataModel::getActiveJawPair();
    deformerParamsEdited_ = false;
    syncEditedDeformerParams_();
    installStageGingivaBuilder( jawPair_, DataModel::GingivaType::RealGingiva, { .realPrepared = preparedDeformers_ } );
    shownTeethTransforms_.clear();
    // shown on the next frame, so a deformer to prepare gets its progress bar
    teethToUpdate_ = DentalBitset::Presets::allTeeth();
    raiseDeformGeneration_();

    dataConnection_ = DataModel::signal().connect( [this, jawPair = jawPair_]( const Event& event )
                                                   { onDataModelEvent_( event, jawPair ); } );
    Logs::info( "Enable real gingiva deformer" );
    return true;
}

bool RealGingivaDeformPlugin::onSmilePluginDisable_()
{
    dataConnection_.disconnect();
    // an edit still held when Settings closed would be lost to the restart that follows a disable; one held while
    // the case closes belongs to no case any more
    if ( deformerParamsEdited_ && jawPair_ == DataModel::getActiveJawPair() )
        applyEditedDeformerParams_();
    deformerParamsEdited_ = false;
    teethToUpdate_.clear();
    teethToSettle_.clear();
    shownTeethTransforms_.clear();
    // a settle task still running is not waited for: it reads none of the plugin, and the generation drops its result
    raiseDeformGeneration_();
    regionsView_.reset();
    jawPair_ = nullptr;
    Logs::info( "Disable real gingiva deformer" );
    return true;
}

void RealGingivaDeformPlugin::preDraw_()
{
    // each change prepares the deformers anew under a progress bar, so a slider is applied once released
    if ( deformerParamsEdited_ && !ImGui::IsAnyItemActive() )
        applyEditedDeformerParams_();
    if ( !preparingDeformers_ && jawPair_ )
    {
        if ( !teethToUpdate_.empty() )
            updateQueued_();
        else if ( !teethToSettle_.empty() )
            settleWhenQuiet_();
    }
    refreshRegionsView_();
}

void RealGingivaDeformPlugin::refreshRegionsView_()
{
    // dropped the moment the mode goes off: the colouring is on the scene, not in Settings
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        regionsView_.reset();
    else
        regionsView_.repaintIfStale();
}

void RealGingivaDeformPlugin::updateQueued_()
{
    auto unpreparedDeformers = collectUnpreparedDeformers_( teethToUpdate_ );
    if ( !unpreparedDeformers.empty() )
    {
        prepareDeformersWithProgress_( std::move( unpreparedDeformers ) );
        return;
    }
    const DentalBitset teethToUpdate = std::move( teethToUpdate_ );
    teethToUpdate_.clear();
    teethToSettle_ = teethToSettle_ | updateGingiva_( teethToUpdate, false );
    lastUpdateTime_ = std::chrono::steady_clock::now();
}

void RealGingivaDeformPlugin::settleWhenQuiet_()
{
    if ( std::chrono::steady_clock::now() - lastUpdateTime_ < cSettleDelay )
    {
        // no frame is drawn while nothing changes, and it is a frame that settles the gingiva
        MR::getViewerInstance().incrementForceRedrawFrames();
        return;
    }
    // the task's end draws a frame, which settles what was queued meanwhile
    if ( settleTaskInFlight_ )
        return;
    const DentalBitset teethToSettle = std::move( teethToSettle_ );
    teethToSettle_.clear();
    if ( Threading::isSingleThread() )
        updateGingiva_( teethToSettle, true );
    else
        startSettleTask_( teethToSettle );
}

void RealGingivaDeformPlugin::startSettleTask_( const DentalBitset& teethToSettle )
{
    auto task = std::make_shared<SettleTask>();
    task->deformGeneration = deformGeneration_;
    task->colorize = Coloring::isColorizeGingiva();
    task->colorGumParams = Coloring::getColorGumParamsRef();
    task->teeth = teethToSettle;
    task->sources = collectGingivaSources_( teethToSettle, Coloring::gingivaColoring() );
    for ( RealGingivaDataSource& source : task->sources )
    {
        source.deformSource.copyToothMeshes();
        source.deformSource.cancelled = &task->cancelled;
    }
    settleTaskInFlight_ = task;
    settleTaskArena_.enqueue( settleTaskGroup_.defer( [task] { runSettleTask_( task ); } ) );
}

void RealGingivaDeformPlugin::runSettleTask_( const std::shared_ptr<SettleTask>& task )
{
    task->jawGingivas = generateJawGingivas_( task->sources, true, nullptr );
    MR::CommandLoop::appendCommand(
        [task]
        {
            if ( sInstance )
                sInstance->finishSettleTask_( task );
        } );
}

void RealGingivaDeformPlugin::finishSettleTask_( std::shared_ptr<SettleTask> task )
{
    // a task waitSettleTask_ has finished already only lets go of its data
    if ( task == settleTaskInFlight_ )
    {
        settleTaskInFlight_.reset();
        if ( jawPair_ )
            showSettleTaskResult_( *task );
    }
    // the data model objects it holds die here, on the main thread, not on the worker that drops the task last
    task->sources.clear();
    task->jawGingivas.clear();
}

void RealGingivaDeformPlugin::raiseDeformGeneration_()
{
    ++deformGeneration_;
    if ( settleTaskInFlight_ )
        settleTaskInFlight_->cancelled = true;
}

bool RealGingivaDeformPlugin::isSettleTaskCurrent_( const SettleTask& task ) const
{
    return task.deformGeneration == deformGeneration_ && task.colorize == Coloring::isColorizeGingiva() &&
        task.colorGumParams == Coloring::getColorGumParamsRef();
}

void RealGingivaDeformPlugin::showSettleTaskResult_( SettleTask& task )
{
    if ( isSettleTaskCurrent_( task ) )
    {
        showJawGingivas_( task.jawGingivas, task.colorize );
        return;
    }
    // the change that outdated it may have queued only one of its jaws
    Logs::debug( "Real gingiva: a remesh outdated by a later change is dropped" );
    teethToSettle_ = teethToSettle_ | task.teeth;
    MR::getViewerInstance().incrementForceRedrawFrames();
}

void RealGingivaDeformPlugin::waitSettleTask_()
{
    if ( !settleTaskInFlight_ )
        return;
    // its result would be dropped, and the flush remeshes these teeth anew right after
    if ( !isSettleTaskCurrent_( *settleTaskInFlight_ ) )
        settleTaskInFlight_->cancelled = true;
    waitSettleTaskGroup_();
    finishSettleTask_( settleTaskInFlight_ );
}

void RealGingivaDeformPlugin::waitSettleTaskGroup_()
{
    // only an enqueue initializes the arena, so an inactive one has no task, and execute would initialize it in vain
    if ( !settleTaskArena_.is_active() )
        return;
    // joined there, the waiting main thread helps with the remesh and runs no other task, such as an animation step
    settleTaskArena_.execute( [this] { settleTaskGroup_.wait(); } );
}

std::vector<RealGingiva::DeformerRequest> RealGingivaDeformPlugin::collectUnpreparedDeformers_(
    const DentalBitset& changedTeeth ) const
{
    std::vector<JawType> changedJawTypes;
    for ( const JawType jawType :
          DataModel::getJawTypesWithGingivaType( jawPair_, DataModel::GingivaType::RealGingiva ) )
        if ( !( changedTeeth & DentalBitset::Presets::jawTeeth( jawType ) ).empty() )
            changedJawTypes.push_back( jawType );
    auto requests = RealGingiva::collectDeformerRequests( jawPair_, changedJawTypes );
    std::erase_if(
        requests,
        [this]( const RealGingiva::DeformerRequest& request ) { return preparedDeformers_->isPrepared( request ); } );
    return requests;
}

void RealGingivaDeformPlugin::prepareDeformersWithProgress_( std::vector<RealGingiva::DeformerRequest> requests )
{
    preparingDeformers_ = true;
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Prepare the gingiva deformer" ),
        [this, requests = std::move( requests ), preparedDeformers = preparedDeformers_]() -> std::function<void()>
        {
            for ( size_t requestIdx = 0; requestIdx < requests.size(); ++requestIdx )
            {
                preparedDeformers->get( requests[requestIdx] );
                MR::ProgressBar::setProgress( float( requestIdx + 1 ) / requests.size() );
            }
            return [this]
            {
                preparingDeformers_ = false;
            };
        } );
}

void RealGingivaDeformPlugin::onDataModelEvent_(
    const Event& event, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( event.type() == Event::Type::RealGingivaChanged )
    {
        // a deformer for the new zero stage is prepared on its first use, as the cache is keyed by its mesh
        const JawType jawType = static_cast<EventDataRealGingivaChanged*>( event.data() )->jawType;
        shownTeethTransforms_.erase( jawType );
        teethToUpdate_ = teethToUpdate_ | DentalBitset::Presets::jawTeeth( jawType );
        raiseDeformGeneration_();
        return;
    }
    const DentalBitset changedTeeth = collectTeethGingivaFollows( event, jawPair, DataModel::ExactToothType::Any );
    if ( changedTeeth.empty() )
        return;
    const bool teethReshaped =
        event.type() == Event::Type::TeethMeshChanged || event.type() == Event::Type::TeethCrownChanged;
    // the shown gingiva and what it was coloured for change on the main thread only, so a worker hands its teeth over
    if ( Threading::isMainThread() )
        queueUpdate_( changedTeeth, teethReshaped );
    else
        MR::CommandLoop::appendCommand( [this, changedTeeth, teethReshaped]()
                                        { queueUpdate_( changedTeeth, teethReshaped ); } );
}

void RealGingivaDeformPlugin::queueUpdate_( const DentalBitset& changedTeeth, const bool teethReshaped )
{
    teethToUpdate_ = teethToUpdate_ | changedTeeth;
    raiseDeformGeneration_();
    // a tooth of a new shape colours the gingiva anew where it stands, which the transforms do not tell
    if ( teethReshaped )
        for ( const ToothID toothId : changedTeeth )
            shownTeethTransforms_.erase( toothId.jawType() );
}

DentalBitset RealGingivaDeformPlugin::updateGingiva_( const DentalBitset& changedTeeth, const bool remeshAllowed )
{
    const bool colorize = Coloring::isColorizeGingiva();
    // a full rebuild does not trust what is shown
    auto jawGingivas = generateJawGingivas_(
        collectGingivaSources_( changedTeeth, Coloring::gingivaColoring() ), remeshAllowed,
        changedTeeth.empty() ? nullptr : &shownTeethTransforms_ );
    return showJawGingivas_( jawGingivas, colorize );
}

std::vector<RealGingivaDataSource> RealGingivaDeformPlugin::collectGingivaSources_(
    const DentalBitset& changedTeeth, const std::optional<ColorGumParams>& colorGumParams )
{
    const int stageIndex = DataModel::getActiveStageIndex();
    std::vector<RealGingivaDataSource> sources;
    for ( const JawType jawType :
          DataModel::getJawTypesWithGingivaType( jawPair_, DataModel::GingivaType::RealGingiva ) )
    {
        if ( !changedTeeth.empty() && ( changedTeeth & DentalBitset::Presets::jawTeeth( jawType ) ).empty() )
            continue;
        if ( !DataModel::hasZeroStageGingiva( jawPair_, jawType ) )
            continue;

        const auto teeth =
            DataModel::getTeethPresented( jawPair_, stageIndex, jawType, DataModel::ExactToothType::Any );
        const auto teethTransforms =
            DataModel::calcTeethStageOrCurrentTransforms( jawPair_, teeth.index(), std::nullopt );
        auto source = collectRealGingivaDataSource(
            jawPair_, jawType, teeth, teethTransforms, preparedDeformers_.get(), colorGumParams );
        if ( !source )
        {
            Logs::error( "Real gingiva of the {} jaw: {}", toString( jawType ), source.error() );
            shownTeethTransforms_.erase( jawType );
            continue;
        }
        sources.push_back( std::move( *source ) );
    }
    return sources;
}

std::vector<RealGingivaDeformPlugin::JawGingiva> RealGingivaDeformPlugin::generateJawGingivas_(
    const std::vector<RealGingivaDataSource>& sources, const bool remeshAllowed,
    const std::unordered_map<JawType, DentalContainer<MR::AffineXf3f>>* shownTeethTransforms )
{
    std::vector<JawGingiva> jawGingivas;
    for ( const RealGingivaDataSource& source : sources )
    {
        const JawType jawType = source.deformSource.jawType;
        const DentalContainer<MR::AffineXf3f>* shownTransformsOfJaw = nullptr;
        if ( shownTeethTransforms )
            if ( const auto shownTransforms = shownTeethTransforms->find( jawType );
                 shownTransforms != shownTeethTransforms->end() )
                shownTransformsOfJaw = &shownTransforms->second;
        jawGingivas.push_back(
            { .jawType = jawType,
              .teethTransforms = source.teethTransforms,
              .gingivaData = generateRealGingivaData( source, remeshAllowed, shownTransformsOfJaw ) } );
    }
    return jawGingivas;
}

DentalBitset RealGingivaDeformPlugin::showJawGingivas_( std::vector<JawGingiva>& jawGingivas, const bool colorize )
{
    DentalBitset remeshPendingTeeth;
    std::vector<GingivaData> gingivaDatas;
    for ( JawGingiva& jawGingiva : jawGingivas )
    {
        const JawType jawType = jawGingiva.jawType;
        if ( !jawGingiva.gingivaData )
        {
            Logs::error( "Real gingiva of the {} jaw: {}", toString( jawType ), jawGingiva.gingivaData.error() );
            shownTeethTransforms_.erase( jawType );
            continue;
        }
        if ( colorize )
            shownTeethTransforms_[jawType] = std::move( jawGingiva.teethTransforms );
        else
            shownTeethTransforms_.erase( jawType );
        if ( jawGingiva.gingivaData->remeshPending )
            remeshPendingTeeth = remeshPendingTeeth | DentalBitset::Presets::jawTeeth( jawType );
        gingivaDatas.push_back( std::move( *jawGingiva.gingivaData ) );
    }
    Gingiva::apply( gingivaDatas );
    return remeshPendingTeeth;
}

MR_REGISTER_RIBBON_ITEM( RealGingivaDeformPlugin )
