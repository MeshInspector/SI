#include "MechanicalArticulatorPlugin.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "Geometry/MechanicalArticulator/MechanicalArticulator.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{
MechanicalArticulatorPlugin* sInstance( nullptr );
}

MechanicalArticulatorPlugin* MechanicalArticulatorPlugin::instance()
{
    return sInstance;
}

MechanicalArticulatorPlugin::MechanicalArticulatorPlugin() : SmileBasePlugin( "Mechanical Articulator Plugin" )
{
    sInstance = this;
}

MechanicalArticulatorPlugin::~MechanicalArticulatorPlugin()
{
    sInstance = nullptr;
}

std::shared_ptr<MechanicalArticulator> MechanicalArticulatorPlugin::initArticulator_()
{
    speed_ = 0.f;
    showSuccess_ = false;
    performanceStatusStr_.clear();
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto jawScanUpper = DataModel::getJawScan( jawPair, JawType::Upper ) )
    {
        if ( const auto jawScanLower = DataModel::getJawScan( jawPair, JawType::Lower ) )
        {
            jawScanLower->setDirtyFlags( MR::DIRTY_ALL );

            jawScanUpper_ = jawScanUpper;
            jawScanLower_ = jawScanLower;
            initialLowerXf_ = jawScanLower->xf();
            initialUpperXf_ = jawScanUpper->xf();
            auto upperToLowerXf = initialLowerXf_.inverse() * initialUpperXf_;

            MechanicalArticulator::Input mai;
            if ( useCrownPart_ )
            {
                {
                    auto& teethAreaLower = jawScanLower->getTeethArea();
                    MR::FaceBitSet teethAreaLowerFaceBitSet( jawScanLower->meshPtr()->topology.getValidFaces().size() );
                    for ( const auto& toothAreaIt : teethAreaLower )
                        teethAreaLowerFaceBitSet |= *toothAreaIt;
                    if ( !teethAreaLowerFaceBitSet.count() )
                        teethAreaLowerFaceBitSet = jawScanLower->meshPtr()->topology.getValidFaces();

                    tgt2srcVerts_.clear();
                    MR::PartMapping mapping;
                    mapping.tgt2srcVerts = &tgt2srcVerts_;

                    mai.lowerJaw.addMeshPart( { *jawScanLower->meshPtr(), &teethAreaLowerFaceBitSet }, mapping );
                }
                {
                    auto& teethAreaUpper = jawScanUpper->getTeethArea();
                    MR::FaceBitSet teethAreaUpperFaceBitSet( jawScanUpper->meshPtr()->topology.getValidFaces().size() );
                    for ( const auto& toothAreaIt : teethAreaUpper )
                        teethAreaUpperFaceBitSet |= *toothAreaIt;
                    if ( !teethAreaUpperFaceBitSet.count() )
                        teethAreaUpperFaceBitSet = jawScanUpper->meshPtr()->topology.getValidFaces();

                    tgt2srcFaces_.clear();
                    MR::PartMapping mapping;
                    mapping.tgt2srcFaces = &tgt2srcFaces_;
                    mai.upperJaw.addMeshPart( { *jawScanUpper->meshPtr(), &teethAreaUpperFaceBitSet }, mapping );
                    mai.upperJaw.transform( upperToLowerXf );
                }
            }
            else
            {
                mai.lowerJaw = *jawScanLower->meshPtr();
                mai.upperJaw = *jawScanUpper->meshPtr();
                mai.upperJaw.transform( upperToLowerXf );
            }
            auto ma = std::make_shared<MechanicalArticulator>( std::move( mai ) );
            jawScanUpper_->removeAllChildren();
            auto sphereObj = std::make_shared<MR::ObjectMesh>();
            auto sphereMesh = std::make_shared<MR::Mesh>( MR::makeSphere( { .5f, 256 } ) );
            sphereMesh->transform( ma->getToCM().inverse() );
            sphereObj->setMesh( sphereMesh );
            sphereObj->setFrontColor( MR::Color::red(), false );
            jawScanUpper_->addChild( sphereObj );
            return ma;
        }
    }
    return nullptr;
}

bool MechanicalArticulatorPlugin::onSmilePluginEnable_()
{
    runAnimation_ = false;
    mechanicalArticulator_ = initArticulator_();
    if ( mechanicalArticulator_ )
        return true;
    return false;
}

void MechanicalArticulatorPlugin::setJawScanUpperXf( MR::AffineXf3f xf )
{
    if ( jawScanUpper_ )
        jawScanUpper_->parent()->setXf( xf );
}

void MechanicalArticulatorPlugin::reset_()
{
    mechanicalArticulator_.reset();
    runAnimation_ = false;
    speed_ = 0.f;
    showSuccess_ = false;
    performanceStatusStr_.clear();
    speedLessThenLimitCounter_ = 0;
    if ( jawScanUpper_ )
    {
        setJawScanUpperXf( initialUpperXf_ );
        jawScanUpper_->selectFaces( {} );
        jawScanUpper_->removeAllChildren();
    }
    if ( jawScanLower_ )
    {
        jawScanLower_->selectFaces( {} );
    }
}

void MechanicalArticulatorPlugin::restart_()
{
    reset_();
    mechanicalArticulator_ = initArticulator_();
}

bool MechanicalArticulatorPlugin::onSmilePluginDisable_()
{
    reset_();
    performanceStatusStr_.clear();
    return true;
}

void MechanicalArticulatorPlugin::visibilityOnEnable_()
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        Visibility::hideAll( jawPair );
        Visibility::setJawScansVisible( true, jawPair );
    }
}

void MechanicalArticulatorPlugin::drawDialogContent_( ImGuiContext* )
{
    bool needUpdateLabel = false;
    ImGui::Text( "%s", _tr( "Mechanical Articulator Plugin" ) );
    ImGui::BeginDisabled( mechanicalArticulator_ == nullptr );
    if ( SI::UI::checkbox( _tr( "Use crown part" ), &useCrownPart_ ) )
    {
        restart_();
        needUpdateLabel = true;
    }
    SI::UI::checkbox( _tr( "Use collider" ), &useCollider_ );
    ImGui::DragFloat( _tr( "Force" ), &forceCoeff_, 1.0f, 1.0f, 100.0f );
    if ( ImGuiHelpers::plainButton( _tr( "Run One Step" ) ) )
    {
        auto addXf = mechanicalArticulator_->run( useCollider_, forceCoeff_ );
        // SP:: here should be (initial) xf magic
        setJawScanUpperXf( addXf );
        needUpdateLabel = true;
    }
    if ( ImGuiHelpers::plainButton( _tr( "Run 10 Steps" ) ) )
    {
        for ( size_t _ = 0; _ < 10; _++ )
            setJawScanUpperXf( mechanicalArticulator_->run( useCollider_, forceCoeff_ ) );
        needUpdateLabel = true;
    }
    if ( ImGuiHelpers::plainButton( _tr( "Run 1000 Steps" ) ) )
    {
        auto startTime = std::chrono::high_resolution_clock::now();
        for ( size_t _ = 1; _ < 1000; _++ )
            mechanicalArticulator_->run( useCollider_, forceCoeff_ );
        setJawScanUpperXf( mechanicalArticulator_->run( useCollider_, forceCoeff_ ) );
        needUpdateLabel = true;

        auto finishTime = std::chrono::high_resolution_clock::now();
        auto duration = finishTime - startTime;

        performanceStatusStr_ = fmt::format( "{}", duration.count() * 1e-9f );
    }
    if ( ImGuiHelpers::plainButton( _tr( "Reset" ) ) )
    {
        restart_();
        needUpdateLabel = true;
    }
    if ( ImGuiHelpers::plainButton( _tr( "Run/Stop Animation" ) ) )
    {
        runAnimation_ = !runAnimation_;
    }
    if ( runAnimation_ )
    {
        setJawScanUpperXf( mechanicalArticulator_->run( useCollider_, forceCoeff_ ) );
    }
    ImGui::Separator();
    if ( mechanicalArticulator_ )
        if ( needUpdateLabel || runAnimation_ )
        {
            auto [velocity, omega] = mechanicalArticulator_->getCurrentVelocity();
            speed_ = velocity.length();
            auto& stat = mechanicalArticulator_->stat;
            {
                statisticsStr_ = fmt::format(
                    f_tr( "NumForces = {}\n TotalForces = {}\n AverageForce = {}" ), stat.numForces, stat.totalForce,
                    stat.averageForce );
                if ( useCollider_ )
                {
                    if ( useCrownPart_ )
                    {
                        MR::FaceBitSet facesToSlectOnObject(
                            jawScanUpper_->meshPtr()->topology.getValidFaces().size() );
                        if ( auto map = tgt2srcFaces_.getMap() )
                        {
                            for ( const MR::FaceId& f : stat.upperJawCollisions )
                                facesToSlectOnObject.set( ( *map )[f] );
                        }
                        jawScanUpper_->selectFaces( facesToSlectOnObject );
                    }
                    else
                    {
                        jawScanUpper_->selectFaces( stat.upperJawCollisions );
                    }
                }
                else
                {
                    MR::VertBitSet vertsToSelect( jawScanLower_->meshPtr()->topology.getValidVerts().size() );
                    if ( useCrownPart_ )
                    {
                        if ( auto map = tgt2srcVerts_.getMap() )
                        {
                            for ( const auto& v : stat.lowerJawCollisionsVerts )
                                vertsToSelect.set( ( *map )[v] );
                        }
                    }
                    else
                    {
                        vertsToSelect = stat.lowerJawCollisionsVerts;
                    }
                    MR::FaceBitSet facesToSlectOnObject =
                        MR::getIncidentFaces( jawScanLower_->meshPtr()->topology, vertsToSelect );
                    jawScanLower_->selectFaces( facesToSlectOnObject );
                }
            }
            if ( runAnimation_ )
            {
                if ( speed_ < speedLimit_ )
                {
                    speedLessThenLimitCounter_++;
                    if ( speedLessThenLimitCounter_ > stopCondition_ )
                    {
                        runAnimation_ = false;
                        showSuccess_ = true;
                    }
                }
                else
                {
                    speedLessThenLimitCounter_ = 0;
                    showSuccess_ = false;
                }
            }
        }
    ImGui::Text( "%s: %f", _tr( "Current speed" ), speed_ );
    ImGui::Text( "%s: %d", _tr( "Current step" ), mechanicalArticulator_->getStep() );
    std::string status = showSuccess_ ? s_tr( "Successful!" ) : s_tr( "In progress..." );
    ImGui::TextColored(
        showSuccess_ ? MR::Color::red() : MR::Color::blue(), "%s: %s", _tr( "Status" ), status.c_str() );
    ImGui::Text( "%s: %s", _tr( "Performance" ), performanceStatusStr_.c_str() );
    ImGui::Text( "%s: %s", _tr( "Statistics" ), statisticsStr_.c_str() );
    if ( mechanicalArticulator_ )
    {
        ImGui::Text(
            "%s",
            fmt::format(
                f_tr( "Time: {}\nCalculationTime: {}\nSimulationTime: {}" ), mechanicalArticulator_->timeStat.time,
                mechanicalArticulator_->timeStat.calculationTime, mechanicalArticulator_->timeStat.simulationTime )
                .c_str() );
    }
    ImGui::EndDisabled();
}

MR_REGISTER_RIBBON_ITEM( MechanicalArticulatorPlugin )
