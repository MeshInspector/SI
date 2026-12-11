#include "PrintingMeshHealer.h"

#include "Geometry/MeshRepair.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRObjectMesh.h"
#include "MRViewer/MRProgressBar.h"

namespace
{

// one kind of issues: its find steps count them, fix runs when any found
struct IssueKind
{
    const char* name = nullptr;
    // progress task and count
    std::vector<
        std::pair<const char*, std::function<MR::Expected<int>( const MR::Mesh&, const MR::ProgressCallback& )>>>
        find;
    const char* fixTask = nullptr;
    std::function<MR::Expected<void>( MR::Mesh&, const MR::ProgressCallback& )> fix; // empty: issues only counted
};

// returns number of found issues, 1 when they could not be counted
int sRepair( const std::shared_ptr<MR::ObjectMesh>& objectMesh, const IssueKind& kind )
{
    auto mesh = objectMesh->varMesh();
    int issuesNumber = 0;
    for ( const auto& [task, count] : kind.find )
    {
        MR::ProgressBar::nextTask( task );
        const auto found = count( *mesh, MR::ProgressBar::callBackSetProgress );
        if ( !found )
        {
            Logs::error( "Failed to check {}; error: {}", kind.name, found.error() );
            return 1;
        }
        issuesNumber += *found;
    }
    if ( issuesNumber > 0 )
    {
        Logs::info( "{} count: {}", kind.name, issuesNumber );
        if ( kind.fix )
        {
            MR::ProgressBar::nextTask( kind.fixTask );
            const auto result = kind.fix( *mesh, MR::ProgressBar::callBackSetProgress );
            if ( !result )
                Logs::error( "Failed to fix {}; error: {}", kind.name, result.error() );
        }
    }
    else
    {
        MR::ProgressBar::nextTask( fmt::format( "No {} found", kind.name ).c_str() );
    }
    return issuesNumber;
}

} // namespace

namespace CaseExport
{

const PrintingMeshHealersEnablement& getDefaultPrintingMeshHealersEnablement()
{
    return MLHelpers::getConfig<PrintingMeshHealersEnablement, "technical.Export.PrintingMeshHealersEnablement">();
}

int getPrintingMeshHealersTries()
{
    return MLHelpers::getConfig<int, "technical.Export.PrintingMeshHealersTries">();
}

float getTolerance()
{
    return MLHelpers::getConfig<float, "technical.Export.PrintingMeshHealersTolerance">();
}

int getProgressStepsCount( const PrintingMeshHealersEnablement& setup )
{
    const int tries = getPrintingMeshHealersTries();
    return ( ( setup.components ? 2 : 0 ) + ( setup.holes ? 2 : 0 ) + ( setup.disorientation ? 2 : 0 ) +
             ( setup.smallTunnes ? 2 : 0 ) + ( setup.selfies ? 2 : 0 ) + ( setup.degeneracies ? 4 : 0 ) ) *
        tries;
}

int healMeshForPrinting( const std::shared_ptr<MR::ObjectMesh>& objectMesh, const PrintingMeshHealersEnablement& setup )
{
    if ( !objectMesh )
        return 0;
    if ( !objectMesh->meshPtr() )
        return 0;

    int issuesNumber = 1;
    int tryNumber = 1;
    const int maxTries = getPrintingMeshHealersTries();
    int maxIssuesNumber = 0;
    const float tolerance = getTolerance();
    while ( issuesNumber > 0 && tryNumber <= maxTries )
    {
        // last is true on every try but the last one, reversed against its name, and first stays off;
        // both to be decided on real models
        const MeshRepair::RepairTry repairTry{ .first = false, .last = tryNumber != maxTries };
        issuesNumber = 0;
        if ( setup.components )
        {
            issuesNumber += sRepair(
                objectMesh,
                { .name = "Small components",
                  .find = { { "Find Components", MeshRepair::countSmallComponents } },
                  .fixTask = "Remove small components",
                  .fix = MeshRepair::removeSmallComponents } );
        }
        if ( setup.holes )
        {
            // counted only: healer this replaced filled none, and filling changes exported mesh - separately
            issuesNumber += sRepair(
                objectMesh,
                { .name = "Small holes", .find = { { "Find small holes", MeshRepair::countSmallHoles } } } );
        }
        if ( setup.disorientation )
        {
            issuesNumber += sRepair(
                objectMesh,
                { .name = "Disorientations",
                  .find = { { "Find Disorientations", MeshRepair::countDisorientedComponents } },
                  .fixTask = "Fix Disorientations",
                  .fix = MeshRepair::fixDisorientations } );
        }
        if ( setup.smallTunnes )
        {
            issuesNumber += sRepair(
                objectMesh,
                { .name = "Small tunnels",
                  .find =
                      { { "Find Small Tunnels",
                          [tolerance]( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
                          { return MeshRepair::countSmallTunnelFaces( mesh, tolerance, progress ); } } },
                  .fixTask = "Fill small tunnels",
                  .fix = [tolerance]( MR::Mesh& mesh, const MR::ProgressCallback& progress )
                  { return MeshRepair::fillSmallTunnels( mesh, tolerance, progress ); } } );
        }
        if ( setup.selfies )
        {
            issuesNumber += sRepair(
                objectMesh,
                { .name = "Self intersections",
                  .find = { { "Find self-intersecting faces", MeshRepair::countSelfIntersectingFaces } },
                  .fixTask = "Fixing self-intersections",
                  .fix = [repairTry]( MR::Mesh& mesh, const MR::ProgressCallback& progress )
                  { return MeshRepair::fixSelfIntersections( mesh, repairTry, progress ); } } );
        }
        if ( setup.degeneracies )
        {
            issuesNumber += sRepair(
                objectMesh,
                { .name = "Degeneracies",
                  .find =
                      { { "Find degenerated faces", MeshRepair::countDegenerateFaces },
                        { "Find multiple edges", MeshRepair::countMultipleEdges },
                        { "Find short edges", [tolerance]( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
                          { return MeshRepair::countShortEdges( mesh, tolerance, progress ); } } },
                  .fixTask = "Fix degeneracies",
                  .fix = [tolerance, repairTry]( MR::Mesh& mesh, const MR::ProgressCallback& progress )
                  { return MeshRepair::fixDegeneracies( mesh, tolerance, repairTry, progress ); } } );
        }
        Logs::info( "Try number: {}, total processed issues count: {}", tryNumber, issuesNumber );
        ++tryNumber;
        maxIssuesNumber = std::max( maxIssuesNumber, issuesNumber );
    }
    return maxIssuesNumber;
}

} // namespace CaseExport
