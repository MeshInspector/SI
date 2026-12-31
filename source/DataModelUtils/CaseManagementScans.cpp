#include "CaseManagementScans.h"

#include "CaseManagementCreateCase.h"

#include "Geometry/MeshFixingUtils.h"

#include "MRMesh/MRMeshLoad.h"

#include <magic_enum/magic_enum.hpp>
#include <tbb/parallel_for_each.h>

namespace
{

MR::Expected<std::shared_ptr<MR::Mesh>, std::string> sLoadScan(
    const std::filesystem::path& path, MR::ProgressCallback progressCb )
{
    auto jawScan = MR::MeshLoad::fromAnySupportedFormat( path, { .callback = progressCb } );
    if ( !jawScan.has_value() )
    {
        return MR::unexpected( fmt::format( f_tr( "Error of loading scan:\n{}" ), MR::utf8string( path ) ) );
    }
    auto& mesh = jawScan.value();
    mesh.pack();
    const std::shared_ptr<MR::Mesh> jawMesh = std::make_shared<MR::Mesh>( std::move( mesh ) );
    return jawMesh;
}

} // namespace

namespace CaseManagement
{

const InitialScansCleanUpSettings& getInitialScansCleanUpSettingsDefault()
{
    return MLHelpers::getConfig<InitialScansCleanUpSettings, "technical.personal.InitialScansCleanUp">();
}

MR::Expected<PrepareScansResult> prepareScans(
    const Utils::CaseType caseType, const std::filesystem::path& upperScan, const std::filesystem::path& lowerScan,
    const bool initialCleanUp, const InitialScansCleanUpSettings& cleanUpSettings,
    const MR::ProgressCallback progressCb )
{
    unsigned int numTasks = 0;
    for ( const auto& path : { upperScan, lowerScan } )
    {
        if ( !path.empty() )
        {
            ++numTasks;
        }
    }
    if ( numTasks == 0 )
    {
        return MR::unexpected( s_tr( "No input data provided" ) );
    }

    const float stepProgress = ( initialCleanUp ? 0.95f : 1.f ) / numTasks;
    float startProgress = 0.f;
    float endProgress = startProgress + stepProgress;
    std::vector<CaseManagement::Scan> scans;
    for ( auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto& scanFile = jawType == JawType::Upper ? upperScan : lowerScan;
        if ( scanFile.empty() )
            continue;

        auto loaded = sLoadScan( scanFile, MR::subprogress( progressCb, startProgress, endProgress ) );
        if ( !loaded )
            return MR::unexpected( loaded.error() );

        scans.push_back( { scanFile, std::move( loaded.value() ), jawType } );
        startProgress += stepProgress;
        endProgress += stepProgress;
    }

    if ( initialCleanUp )
    {
        // type with no limit of its own, Braces of card of CMS, is not decimated
        const auto& limits = cleanUpSettings.MaximumTrianglesNumberPerScanPerCaseType;
        const auto limit = limits.find( caseType );
        if ( limit == limits.end() )
            Logs::warn(
                "No limit of triangles for case type {}: scans are not decimated", magic_enum::enum_name( caseType ) );
        tbb::parallel_for_each(
            scans.begin(), scans.end(),
            [&cleanUpSettings,
             maxTriangles = limit == limits.end() ? std::optional<int>{} : limit->second]( CaseManagement::Scan& scan )
            {
                auto& mesh = scan.mesh;
                const int facesBefore = mesh->topology.numValidFaces();
                MeshFixingUtils::initialClean(
                    *mesh, cleanUpSettings.siFixIterations, cleanUpSettings.maxTunnelLength,
                    cleanUpSettings.expandTunnelArea, cleanUpSettings.fixTunnelsIterations );
                if ( maxTriangles )
                    MeshFixingUtils::decimate(
                        *mesh, *maxTriangles, cleanUpSettings.MaximumTriangleAspectRatioIfDecimate );
                mesh->pack();
                const int facesAfter = mesh->topology.numValidFaces();
                Logs::info( "Cleaning up complete. Num triangles changed from {} to {}", facesBefore, facesAfter );
            } );
        if ( !MR::reportProgress( progressCb, 1.f ) )
            return MR::unexpectedOperationCanceled();
    }

    PrepareScansResult prepared;
    prepared.scans = std::move( scans );
    return prepared;
}

bool createCaseFromScans(
    const std::string& fileName, DataModel::CaseMetadata&& caseMetadata, const PrepareScansResult& preparedScans,
    DataModel::ToothChart&& toothChart, const bool keepOriginalScansInCase, const std::string& treatmentPlanStrategy,
    const DentalContainer<DataModel::ClinicalRestriction>& treatmentRestrictions,
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions )
{
    if ( preparedScans.scans.empty() )
        return false;

    caseMetadata.openCaseCounter = 1;
    caseMetadata.openCaseTime = std::chrono::system_clock::now();

    DataModel::Case::instance().init();
    DataModel::Case::instance().setCaseMetadata( std::move( caseMetadata ) );
    // appended, not replaced: name may have dot of its own
    DataModel::Case::instance().setCaseFileName(
        PathUtils::stringToPath( fileName ) += DataModel::getCaseFileExtension( DataModel::CaseFileType::Default ) );

    std::shared_ptr<MR::Mesh> upper;
    std::shared_ptr<MR::Mesh> lower;
    for ( const auto& scan : preparedScans.scans )
    {
        if ( scan.jawType == JawType::Upper )
            upper = scan.mesh;
        else
            lower = scan.mesh;
    }

    // case of CMS may be of type no product works by, ModelPreparation of service: its revision is of default one
    const auto caseType = DataModel::Case::instance().getCaseType();
    const auto jawPairType = productCaseType( caseType );
    if ( jawPairType != caseType )
        Logs::info(
            "Case of type {} gets revision of type {}", magic_enum::enum_name( caseType ),
            magic_enum::enum_name( jawPairType ) );
    const auto jawPair = DataModel::Case::instance().addJawScans(
        upper, lower, std::move( toothChart ), keepOriginalScansInCase, jawPairType );
    if ( jawPair )
    {
        jawPair->setTreatmentPlanStrategy( treatmentPlanStrategy );
        jawPair->setStageRestrictions( stageRestrictions );
        jawPair->setTreatmentRestrictions( treatmentRestrictions );
    }
    return jawPair.operator bool();
}

} // namespace CaseManagement
