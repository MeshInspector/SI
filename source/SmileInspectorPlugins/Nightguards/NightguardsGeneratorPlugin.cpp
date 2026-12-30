#include "NightguardsGeneratorPlugin.h"

#include "SmileInspectorPlugins/PointInterpolationWidgets.h"

#include "SmileInspectorCommonPlugins/OcclusalMidPlaneGraphics.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"

#include "DataModel/Nightguard.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRRibbonRegisterItem.h"
// #pragma optimize( "", off )

namespace
{
// Not plain "Nightguards Generator": RibbonSchemaHolder::addItem keeps whichever item of a name comes
// first, so a key must not collide with one a linked library registers; client layouts name this one.
constexpr const char* NIGHTGUARDSGENERATOR_PLUGIN_NAME = "SI Nightguards Generator";
NightguardsGeneratorPlugin* sInstance{ nullptr };

const Geometry::Nightguard::GeneratorSettings& getGeneratorSettings()
{
    return MLHelpers::getConfig<Geometry::Nightguard::GeneratorSettings, "technical.personal.NightguardGenerator">();
}

class DraftData : public MR::ObjectMesh, public DataModel::SerializationPreventer
{};

} // namespace

NightguardsGeneratorPlugin::NightguardsGeneratorPlugin()
  : SmileBasePlugin( NIGHTGUARDSGENERATOR_PLUGIN_NAME, WorkflowType::NightguardsGenerator, MR::StatePluginTabs::Other )
{
    sInstance = this;
}

NightguardsGeneratorPlugin::~NightguardsGeneratorPlugin()
{
    sInstance = nullptr;
}

NightguardsGeneratorPlugin* NightguardsGeneratorPlugin::instance()
{
    return sInstance;
}

std::string NightguardsGeneratorPlugin::disableReason_() const
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
        for ( const auto jawType : DataModel::getActiveJawTypes() )
        {
            if ( DataModel::getCrowns( jawPair, jawType ).count() )
            {
                return "";
            }
        }
    return s_tr( "Incomplete segmentation" );
}

void clearAllTrimlines()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto& availableJaws = DataModel::getActiveJawTypes();
    for ( const auto jawType : availableJaws )
    {
        if ( auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            jawScan->setNightguardTrimLine( {} );
        }
    }
}

void NightguardsGeneratorPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( ImGuiHelpers::plainButton( _tr( "All" ) ) )
    {
        range_ = 8;
        run_();
    }
    ImGui::SameLine();
    if ( ImGuiHelpers::plainButton( "6:6" ) )
    {
        range_ = 6;
        run_();
    }
    ImGui::SameLine();
    if ( ImGuiHelpers::plainButton( "5:5" ) )
    {
        range_ = 5;
        run_();
    }
    ImGui::SameLine();
    if ( ImGuiHelpers::plainButton( "4:4" ) )
    {
        range_ = 4;
        run_();
    }

    if ( ImGuiHelpers::plainButton( _tr( "Reset Visible Line(s)" ) ) )
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const auto& availableJaws = DataModel::getActiveJawTypes();
        for ( const auto jawType : availableJaws )
        {
            const bool currentViewport = MLHelpers::getConfig<
                bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();
            MR::ViewportMask viewportMask =
                currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();

            if ( auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
            {
                if ( jawScan->globalVisibility( viewportMask ) )
                {
                    if ( contourWidget_.contains( jawType ) )
                    {
                        contourWidget_[jawType]->clear();
                        jawScan->setNightguardTrimLine( {} );
                    }
                }
            }
        }
    }
    if ( ImGuiHelpers::plainButton( _tr( "Rebuild Visible Line(s)" ) ) )
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const auto& availableJaws = DataModel::getActiveJawTypes();
        for ( const auto jawType : availableJaws )
        {
            const bool currentViewport = MLHelpers::getConfig<
                bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();
            MR::ViewportMask viewportMask =
                currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();

            if ( auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
                if ( jawScan->globalVisibility( viewportMask ) )
                {
                    SCOPED_HISTORY( _t( "Rebuild trimline" ) );
                    rebuildTrimLine_( jawType );
                }
        }
    }

    if ( SI::UI::slider( _tr( "Upper jaw lift" ), jawLiftUp_, 0.f, 10.f, "%.1f mm" ) )
    {
        updateShifts_();
    }
    SI::UI::checkbox( _tr( "Add support" ), &addSupport_ );
    ImGui::BeginDisabled( !bothJaw_ );
    if ( SI::UI::checkbox( _tr( "Plane" ), &usePlane_ ) )
    {
        if ( planesGfx_ )
        {
            planesGfx_->setVisible( usePlane_ );
            if ( usePlane_ )
                estimatePlane_();
        }
        updateDraftsVisibility_();
    }
    ImGui::BeginDisabled( !usePlane_ );
    ImGui::SameLine();
    if ( ImGuiHelpers::plainButton( _tr( "Estimate plane" ) ) )
        estimatePlane_();
    if ( SI::UI::slider( _tr( "Plane position" ), planeLiftUp_, 0.f, 20.f, "%.1f mm" ) )
    {
        updateShifts_();
    }

    ImGui::EndDisabled();
    ImGui::EndDisabled();

    ImGui::BeginDisabled( !jawOptionsAvailable_() );
    SI::UI::checkbox( _tr( "Antagonist imprints" ), &antagonistImprints_ );
    if ( Application::isDeveloperMode() )
    {
        ImGui::BeginDisabled( !antagonistImprints_ );
        int imprintsMethod = int( imprintsMethod_ );
        if ( SI::UI::radioButton(
                 _tr( "Press in" ), &imprintsMethod, int( Geometry::Nightguard::ImprintsMethod::PressIn ) ) )
            imprintsMethod_ = Geometry::Nightguard::ImprintsMethod( imprintsMethod );
        ImGui::SameLine();
        if ( SI::UI::radioButton(
                 _tr( "Press Adv" ), &imprintsMethod, int( Geometry::Nightguard::ImprintsMethod::PressInAdvanced ) ) )
            imprintsMethod_ = Geometry::Nightguard::ImprintsMethod( imprintsMethod );
        SI::UI::slider( _tr( "Imprints detection distance" ), imprintsDistance_, 0.f, 1.f, "%.2f mm" );
        SI::UI::slider( _tr( "Imprints depth" ), imprintsDepth_, 0.f, 1.f, "%.2f mm" );
        ImGui::EndDisabled();
    }
    if ( SI::UI::checkbox( _tr( "Upper jaw" ), &generateUpper_ ) )
    {
        if ( !generateUpper_ )
            generateLower_ = true;
        updateDraftsVisibility_();
    }
    ImGui::SameLine();
    if ( SI::UI::checkbox( _tr( "Lower jaw" ), &generateLower_ ) )
    {
        if ( !generateLower_ )
            generateUpper_ = true;
        updateDraftsVisibility_();
    }
    ImGui::EndDisabled();

    if ( SI::UI::checkbox( _tr( "Draft visibility" ), &draftVisibility_ ) )
        updateDraftsVisibility_();
    const float menuScaling = MR::UI::scale();
    const float buttonWidth = ImGuiHelpers::calcItemWidth( 2 );
    const ImVec2 buttonSize( buttonWidth, 32 * menuScaling );
    float rightPos = ImGui::GetContentRegionAvail().x - buttonWidth + ImGui::GetStyle().FramePadding.x;

    SI::UI::slider( _tr( "Thickness" ), thickness_, 1.f, 5.f );
    ImGui::SetCursorPosX( rightPos );
    if ( SI::UI::button( SI::UI::ButtonType::Main, _tr( "Build Nightguards" ), buttonSize ) )
        generateNightguards_();
}

void NightguardsGeneratorPlugin::estimatePlane_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( auto jawScanLower = DataModel::getJawScan( DataModel::getActiveJawPair(), JawType::Lower ) )
        if ( auto jawScanUpper = DataModel::getJawScan( DataModel::getActiveJawPair(), JawType::Upper ) )
        {
            Geometry::Nightguard::EstimatePlaneInput input;
            input.lowerJawScan = jawScanLower->sharedMesh();
            input.upperJawScan = jawScanUpper->sharedMesh();

            auto& teethAreaLower = jawScanLower->getTeethArea();
            for ( const auto& toothAreaIt : teethAreaLower )
            {
                int number = toothAreaIt.id().number();
                if ( number <= range_ )
                {
                    Geometry::Nightguard::GeneratorUnit unit{ *toothAreaIt, toothAreaIt.id().fdi() };
                    input.lowerUnits.push_back( std::move( unit ) );
                }
            }

            auto& teethAreaUpper = jawScanUpper->getTeethArea();
            for ( const auto& toothAreaIt : teethAreaUpper )
            {
                int number = toothAreaIt.id().number();
                if ( number <= range_ )
                {
                    Geometry::Nightguard::GeneratorUnit unit{ *toothAreaIt, toothAreaIt.id().fdi() };
                    input.upperUnits.push_back( std::move( unit ) );
                }
            }

            input.origin = lowerJawOrigin_;
            input.upperXfToLower = jawScanUpper->xf() * jawScanLower->xf().inverse();
            input.thickness = thickness_;
            input.occlusalDirection = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Lower );
            auto out = Geometry::Nightguard::EstimatePlane( input );
            planeLiftUp_ = out.planeShift;
            jawLiftUp_ = out.upperJawShift;
            updateShifts_();
        }
}

Workflow::IWorkflowState::Work NightguardsGeneratorPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Workflow::IWorkflowState::Work work;
    for ( const auto jawType : DataModel::getActiveJawTypes() )
    {
        if ( DataModel::getNightguard( jawPair, jawType ) )
            return {};
        if ( DataModel::hasCrowns( jawPair, jawType ) )
            work.hasWork = true;
    }
    return work;
}

MR::AffineXf3f NightguardsGeneratorPlugin::biteWorldXf_( const DataModel::JawScan& jawScan ) const
{
    const MR::AffineXf3f worldXf = jawScan.worldXf();
    if ( jawScan.getJawType() != JawType::Upper )
        return worldXf;
    const auto jaw = DataModel::getJaw( DataModel::getActiveJawPair(), JawType::Upper );
    if ( !jaw )
        return worldXf;
    const MR::AffineXf3f parentXf = jaw->parent() ? jaw->parent()->worldXf() : MR::AffineXf3f{};
    return parentXf * upperInitialXf_ * jaw->worldXf().inverse() * worldXf;
}

bool NightguardsGeneratorPlugin::jawOptionsAvailable_() const
{
    return bothJaw_ && !usePlane_;
}

bool NightguardsGeneratorPlugin::isJawSelected_( JawType jawType ) const
{
    if ( !jawOptionsAvailable_() )
        return true;
    return jawType == JawType::Upper ? generateUpper_ : generateLower_;
}

void NightguardsGeneratorPlugin::updateDraftsVisibility_()
{
    for ( const auto& [jawType, draft] : draftsMap_ )
        if ( draft )
            draft->setVisible( draftVisibility_ && isJawSelected_( jawType ) );
}

Geometry::Nightguard::GeneratorSettings NightguardsGeneratorPlugin::getGeneratorSettingsAdjustedByUI() const
{
    auto settings = getGeneratorSettings();
    settings.thickness = thickness_;
    settings.addSupport = addSupport_;
    settings.usePlane = usePlane_;
    settings.antagonistImprints = antagonistImprints_ && jawOptionsAvailable_();
    settings.antagonistImprintsMethod = imprintsMethod_;
    settings.antagonistImprintsDistance = imprintsDistance_;
    settings.antagonistImprintsDepth = imprintsDepth_;
    return settings;
}

void NightguardsGeneratorPlugin::readSettingsFromSettings_()
{
    auto settings = getGeneratorSettings();
    thickness_ = settings.thickness;
    addSupport_ = settings.addSupport;
    usePlane_ = settings.usePlane;
    antagonistImprints_ = settings.antagonistImprints;
    imprintsMethod_ = settings.antagonistImprintsMethod;
    imprintsDistance_ = settings.antagonistImprintsDistance;
    imprintsDepth_ = settings.antagonistImprintsDepth;
    generateUpper_ = true;
    generateLower_ = true;
}

void NightguardsGeneratorPlugin::updateCreateDraftObject_( std::shared_ptr<MR::Mesh> mesh, JawType jawType )
{
    if ( draftsMap_.contains( jawType ) )
    {
        draftsMap_[jawType]->setMesh( mesh );
        draftsMap_[jawType]->setVisible( true );
    }
    else
    {
        if ( auto jawScan = DataModel::getJawScan( DataModel::getActiveJawPair(), jawType ) )
        {
            auto draft = std::make_shared<DraftData>();
            auto color = MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.Nightguard">();
            draft->setFrontColor( color, false );
            draft->setBackColor( color );
            draft->setMesh( mesh );
            draft->setName( "Nightguard Draft" );
            draft->setAncillary( false );
            jawScan->addChild( draft );
            draftsMap_[jawType] = draft;
        }
    }
}

Geometry::Nightguard::GeneratorInput NightguardsGeneratorPlugin::collectInput_(
    std::shared_ptr<DataModel::JawScan> jawScan )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    JawType jawType = jawScan->getJawType();
    auto& teethArea = jawScan->getTeethArea();
    Geometry::Nightguard::GeneratorInput generatorInput{ getGeneratorSettingsAdjustedByUI(), jawScan->sharedMesh() };
    generatorInput.occlusalDirection = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );
    generatorInput.facialDirection = DataModel::getJawFacialDirectionLocal( jawPair, jawType );
    generatorInput.origin = DataModel::getJawOriginLocal( jawPair, jawType );
    generatorInput.trimline = jawScan->getNightguardTrimLine();
    if ( generatorInput.settings.antagonistImprints )
    {
        if ( const auto antagonist = DataModel::getJawScan( jawPair, getOppositeJaw( jawType ) ) )
        {
            generatorInput.antagonistScan = antagonist->sharedMesh();
            generatorInput.antagonistXf = jawScan->worldXf().inverse() * antagonist->worldXf();
            generatorInput.antagonistBiteXf = biteWorldXf_( *jawScan ).inverse() * biteWorldXf_( *antagonist );
        }
    }

    for ( const auto& toothAreaIt : teethArea )
    {
        int number = toothAreaIt.id().number();
        if ( number <= range_ )
        {
            Geometry::Nightguard::GeneratorUnit unit{ *toothAreaIt, toothAreaIt.id().fdi() };
            generatorInput.units.push_back( std::move( unit ) );
        }
    }
    return generatorInput;
}

std::vector<MR::MeshTriPoint> NightguardsGeneratorPlugin::initUpdateDraft_(
    std::shared_ptr<DataModel::JawScan> jawScan )
{
    Geometry::Nightguard::GeneratorInput generatorInput = collectInput_( jawScan );
    if ( !generatorInput.units.size() )
        return {};

    auto prepareResult = Geometry::Nightguard::Prepare( generatorInput );
    JawType jawType = jawScan->getJawType();
    updateCreateDraftObject_( prepareResult.draft, jawType );
    if ( jawType == JawType::Lower )
        lowerJawOrigin_ = prepareResult.origin;
    return prepareResult.contour;
}

void NightguardsGeneratorPlugin::visibilityOnEnable_()
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        Visibility::hideAll( jawPair );
        Visibility::setJawScansVisible( true, jawPair );
        Visibility::setNightguardsVisible( false, jawPair );
    }
}

void NightguardsGeneratorPlugin::updateCreateNightguardObject_( std::shared_ptr<MR::Mesh> mesh, JawType jawType )
{
    if ( !nightguardsMap_.contains( jawType ) || !nightguardsMap_[jawType] )
    {
        auto nightguard = DataModel::getNightguard( DataModel::getActiveJawPair(), jawType );
        if ( !nightguard )
        {
            nightguard = std::make_shared<DataModel::Nightguard>();
            nightguard->setName( nightguard->typeName() );
        }
        nightguardsMap_[jawType] = nightguard;
        DataModel::addNightguard( DataModel::getActiveJawPair(), jawType, nightguard );
    }
    nightguardsMap_[jawType]->setMesh( mesh );
    nightguardsMap_[jawType]->setVisible( true );
}

void NightguardsGeneratorPlugin::generateNightguards_()
{
    SET_BUSY_BLOCK
    for ( auto& draft : draftsMap_ )
    {
        if ( draft.second )
        {
            draft.second->setVisible( false );
        }
        auto jawPair = DataModel::getActiveJawPair();
        if ( !isJawSelected_( draft.first ) )
        {
            DataModel::removeNightguard( jawPair, draft.first );
            nightguardsMap_.erase( draft.first );
            continue;
        }
        if ( auto jawScan = DataModel::getJawScan( jawPair, draft.first ) )
        {
            auto contour = contourWidget_[draft.first]->get();
            std::vector<MR::Vector3f> trimline;
            for ( const auto& mtp : contour )
                trimline.push_back( draft.second->meshPtr()->triPoint( mtp ) );

            jawScan->setNightguardTrimLine( std::move( trimline ) );
            auto input = collectInput_( jawScan );
            std::shared_ptr<MR::Plane3f> plane_ptr;
            if ( usePlane_ )
            {
                auto occlusalDirection = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Lower );
                float upperJawShift = 0.f;
                if ( draft.first == JawType::Upper )
                {
                    upperJawShift = jawLiftUp_;
                }
                auto p = lowerJawOrigin_ + ( planeLiftUp_ - upperJawShift ) * occlusalDirection;
                MR::Plane3f plane = MR::Plane3f::fromDirAndPt( occlusalDirection, p );
                plane_ptr = std::make_shared<MR::Plane3f>( std::move( plane ) );
            }
            if ( draft.first != JawType::Upper )
            {
                input.settings.addSupport = false;
            }
            auto res = Geometry::Nightguard::Constructor( input, plane_ptr );
            updateCreateNightguardObject_( res.nightguard, draft.first );
        }
    }
}

void NightguardsGeneratorPlugin::syncContour_( JawType jawType )
{
    if ( auto jawScan = DataModel::getJawScan( DataModel::getActiveJawPair(), jawType ) )
    {
        if ( draftsMap_.contains( jawType ) && draftsMap_[jawType] )
        {
            const MR::Mesh& m = *draftsMap_[jawType]->meshPtr();
            auto contour = contourWidget_[jawType]->get();
            std::vector<MR::Vector3f> toSavePoints;
            for ( auto mtp : contour )
                toSavePoints.push_back( m.triPoint( mtp ) );

            jawScan->setNightguardTrimLine( std::move( toSavePoints ) );
        }
    }
}

bool NightguardsGeneratorPlugin::run_( bool clear )
{
    SET_BUSY_BLOCK
    if ( clear )
    {
        clearAllTrimlines();
        for ( const auto& n : nightguardsMap_ )
        {
            n.second->setVisible( false );
        }
    }
    reset_();
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto& availableJaws = DataModel::getActiveJawTypes();

    int numJaws = 0;
    for ( const auto jawType : availableJaws )
    {
        if ( auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            auto contour = initUpdateDraft_( jawScan );
            if ( !draftsMap_.contains( jawType ) )
                continue;
            contourWidget_[jawType] = std::make_shared<ContourWidget>();
            auto onContourChangedCustomCallback = [this, jawType]( bool stop )
            {
                if ( stop )
                    syncContour_( jawType );
            };
            if ( !contourWidget_[jawType]->start(
                     draftsMap_[jawType], &contour, true, onContourChangedCustomCallback, nullptr ) )
                return false;
            numJaws++;
        }
    }
    bothJaw_ = numJaws == 2;
    updateDraftsVisibility_();
    setupPlanesGfx_();
    if ( usePlane_ && bothJaw_ )
    {
        estimatePlane_();
    }
    return true;
}

bool NightguardsGeneratorPlugin::onSmilePluginEnable_()
{
    draftVisibility_ = true;
    readSettingsFromSettings_();
    upperInitialXf_ = {};
    if ( auto jaw = DataModel::getJaw( DataModel::getActiveJawPair(), JawType::Upper ) )
        upperInitialXf_ = jaw->xf();

    if ( !run_( false ) )
    {
        onSmilePluginDisable_();
        return false;
    }

    MR::getViewerInstance().getGlobalHistoryStore()->clear();
    return true;
}

void NightguardsGeneratorPlugin::reset_()
{
    const auto& availableJaws = DataModel::getActiveJawTypes();
    for ( const auto jawType : availableJaws )
    {
        if ( contourWidget_[jawType] )
        {
            contourWidget_[jawType]->stop();
        }
    }
    contourWidget_.clear();
    for ( auto& draft : draftsMap_ )
    {
        if ( draft.second )
        {
            draft.second->removeAllChildren();
            draft.second->detachFromParent();
        }
    }
    draftsMap_.clear();
    for ( auto& nightguard : nightguardsMap_ )
    {
        if ( nightguard.second )
        {
            nightguard.second->setPickable( true );
        }
    }
    nightguardsMap_.clear();
    if ( planesGfx_ )
    {
        planesGfx_->detachFromParent();
        planesGfx_.reset();
    }
}

bool NightguardsGeneratorPlugin::onSmilePluginDisable_()
{
    reset_();
    if ( auto jawScan = DataModel::getJaw( DataModel::getActiveJawPair(), JawType::Upper ) )
        jawScan->setXf( upperInitialXf_ );
    return true;
}

void NightguardsGeneratorPlugin::rebuildTrimLine_( JawType jawType )
{
    if ( !contourWidget_.contains( jawType ) )
        return;
    contourWidget_[jawType]->clear();
    if ( auto jaw = DataModel::getJawScan( DataModel::getActiveJawPair(), jawType ) )
    {
        jaw->setNightguardTrimLine( {} );
        auto trimline = initUpdateDraft_( jaw );
        contourWidget_[jawType]->update( &trimline );
        updateDraftsVisibility_();
    }
}

void NightguardsGeneratorPlugin::updateShifts_()
{
    if ( !bothJaw_ )
    {
        return;
    }
    auto jawPair = DataModel::getActiveJawPair();
    if ( auto jawScan = DataModel::getJaw( jawPair, JawType::Upper ) )
    {
        MR::Vector3f occlusalDirection = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Upper );
        MR::AffineXf3f liftTr = MR::AffineXf3f::translation( -jawLiftUp_ * occlusalDirection );
        jawScan->setXf( liftTr * upperInitialXf_ );
    }
    if ( planesGfx_ )
    {
        planesGfx_->setVisible( usePlane_ );
        if ( auto jawScan = DataModel::getJawScan( jawPair, JawType::Lower ) )
        {
            const auto occlusalDirection = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Lower );
            const auto facialDirection = DataModel::getJawFacialDirectionLocal( jawPair, JawType::Lower );
            planesGfx_->updatePosition(
                lowerJawOrigin_ + planeLiftUp_ * occlusalDirection, occlusalDirection, facialDirection,
                MR::cross( occlusalDirection, facialDirection ) );
        }
    }
}

void NightguardsGeneratorPlugin::setupPlanesGfx_()
{
    if ( !bothJaw_ )
    {
        return;
    }
    if ( planesGfx_ )
    {
        planesGfx_->detachFromParent();
        planesGfx_.reset();
    }
    auto jawPair = DataModel::getActiveJawPair();
    if ( auto jawScan = DataModel::getJawScan( jawPair, JawType::Lower ) )
    {
        OcclusalMidPlaneGraphics::Params params;
        params.occlusalPlaneColors.color = MR::Color(
            MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.OcclusalPlaneColor">() );

        params.midPlaneColors.color =
            MR::Color( MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.MidPlaneColor">() );

        params.occlusalPlaneColors.borderColor = MR::Color(
            MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.OcclusalPlaneBorderColor">() );

        params.midPlaneColors.borderColor = MR::Color(
            MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.MidPlaneBorderColor">() );

        params.highlightBorders =
            MLHelpers::getConfig<bool, "technical.Plugins.LibraryEditorPlugin.HighlightBorders">();
        params.radius = MLHelpers::getConfig<float, "technical.Plugins.LibraryEditorPlugin.planesRadius">();
        params.pointsCount = 100;

        planesGfx_ = std::make_shared<OcclusalMidPlaneGraphics>( params );
        planesGfx_->setOcclusalPlaneVisible( true );
        planesGfx_->setMidplanelVisible( false );

        auto occlusalDirection = DataModel::getJawOcclusalDirectionLocal( jawPair, JawType::Lower );
        auto facialDirection = DataModel::getJawFacialDirectionLocal( jawPair, JawType::Lower );
        planesGfx_->updatePosition(
            lowerJawOrigin_, occlusalDirection, facialDirection, MR::cross( occlusalDirection, facialDirection ) );
        jawScan->addChild( planesGfx_ );
        planesGfx_->setVisible( usePlane_ );
    }
}

MR_REGISTER_RIBBON_ITEM( NightguardsGeneratorPlugin )
