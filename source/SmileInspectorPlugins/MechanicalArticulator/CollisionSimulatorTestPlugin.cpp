#include "CollisionSimulatorTestPlugin.h"

#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "Geometry/MechanicalArticulator/CollisionSimulator.h"
#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRBestFit.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{
CollisionSimulatorTestPlugin* sInstance( nullptr );
}

CollisionSimulatorTestPlugin* CollisionSimulatorTestPlugin::instance()
{
    return sInstance;
}

CollisionSimulatorTestPlugin::CollisionSimulatorTestPlugin() : SmileBasePlugin( "Collision Simulator Test Plugin" )
{
    sInstance = this;
}

CollisionSimulatorTestPlugin::~CollisionSimulatorTestPlugin()
{
    sInstance = nullptr;
}

bool CollisionSimulatorTestPlugin::onSmilePluginEnable_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto jawScan = DataModel::getJawScan( jawPair, JawType::Upper ) )
    {
        jawScan_ = jawScan;
        collisionSimulator_ = std::make_shared<CollisionSimulator>();

        MR::Mesh m = *jawScan->meshPtr();
        collisionSimulator_->init( m );
        return StateBasePlugin::onEnable_();
    }
    return false;
}

bool CollisionSimulatorTestPlugin::onSmilePluginDisable_()
{
    collisionSimulator_.reset();
    jawScan_->setXf( {} );
    return true;
}

std::pair<MR::Vector3f, MR::Vector3f> CollisionSimulatorTestPlugin::getForceByIndex( int idx, float k )
{
    MR::VertId v( idx );
    auto xf = jawScan_->xf();
    auto pushPoint = xf( jawScan_->meshPtr()->points[v] );
    auto n = xf.A * MR::Vector3f::plusZ();
    return { k * 90 * n, pushPoint };
}

void CollisionSimulatorTestPlugin::moveIt_()
{
    std::vector<std::pair<MR::Vector3f, MR::Vector3f>> forces;
    forces.push_back( getForceByIndex( 27555, .5f ) );
    // forces.push_back( getForceByIndex( 49679, -.5f ) );
    jawScan_->setXf( collisionSimulator_->run( forces ) );
}

void CollisionSimulatorTestPlugin::drawDialogContent_( ImGuiContext* )
{
    ImGui::Text( "%s", _tr( "Collision Simulator Test Plugin" ) );
    bool needUpdateLabel = false;
    ImGui::BeginDisabled( jawScan_ == nullptr );
    if ( ImGuiHelpers::plainButton( _tr( "Run step" ) ) )
    {
        moveIt_();
        needUpdateLabel = true;
    }
    if ( ImGuiHelpers::plainButton( _tr( "Run 10 steps" ) ) )
    {
        for ( size_t i = 0; i < 10; i++ )
            moveIt_();
        needUpdateLabel = true;
    }
    if ( ImGuiHelpers::plainButton( _tr( "Run inertion step" ) ) )
    {
        jawScan_->setXf( collisionSimulator_->run( {} ) );
        needUpdateLabel = true;
    }

    ImGui::Separator();
    // Animation
    if ( ImGuiHelpers::plainButton( _tr( "Run force animation" ) ) )
    {
        runForceAnimation_ = true;
        runInertionAnimation_ = false;
    }
    if ( ImGuiHelpers::plainButton( _tr( "Run inertion animation" ) ) )
    {
        runInertionAnimation_ = true;
        runForceAnimation_ = false;
    }
    if ( ImGuiHelpers::plainButton( _tr( "Stop" ) ) )
    {
        runForceAnimation_ = false;
        runInertionAnimation_ = false;
    }

    // Calc
    if ( runForceAnimation_ )
    {
        moveIt_();
    }
    if ( runInertionAnimation_ )
    {
        jawScan_->setXf( collisionSimulator_->run( {} ) );
    }
    if ( collisionSimulator_ )
        if ( needUpdateLabel || runForceAnimation_ || runInertionAnimation_ )
        {
            auto [velocity, omega] = collisionSimulator_->getCurrentVelocity();
            speed_ = velocity.length();
        }
    ImGui::Text( "%s: %f", _tr( "Current speed" ), speed_ );
    ImGui::Text( "%s: %d", _tr( "Current step" ), collisionSimulator_->getStep() );
    ImGui::EndDisabled();
}

MR_REGISTER_RIBBON_ITEM( CollisionSimulatorTestPlugin )
