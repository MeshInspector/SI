#include "CaseExport.h"

#include "PrintableModelUtils.h"
#include "TeethContacts.h"
#include "TrimlineDentalUtils.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/TeethContact.h"
#include "DataModel/ToothPairId.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRLinesSave.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRPolyline.h"

namespace CaseExport
{

DentalContainer<std::shared_ptr<DataModel::Tooth>> getTeethForExport(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType )
{
    return DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
}

DentalContainer<std::shared_ptr<DataModel::Tooth>> getTeethPresentedForExport(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int stageIndex, JawType jawType )
{
    return DataModel::getTeethPresented( jawPair, stageIndex, jawType, DataModel::ExactToothType::Any );
}

DentalBitset getTeethIdsForExport( const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType )
{
    return DataModel::getTeethIds( jawPair, jawType, DataModel::ExactToothType::Any );
}

DentalBitset getTeethIdsPresentedForExport(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int stageIndex, JawType jawType )
{
    return DataModel::getTeethIdsPresented( jawPair, stageIndex, jawType, DataModel::ExactToothType::Any );
}

bool saveJson( const Json::Value& json, const std::filesystem::path& jsonPath )
{
    std::ofstream os( jsonPath );
    if ( os.is_open() )
    {
        os << json;
        os.close();
        return true;
    }
    Logs::error( "Failed to create file; path: {}", PathUtils::pathToString( jsonPath ) );
    return false;
}

bool writeVector3fToFile( const std::vector<MR::Vector3f>& data, const std::filesystem::path& filePath )
{
    std::ofstream file( filePath );
    if ( !file.is_open() )
    {
        Logs::error( "Cannot open file: {}", PathUtils::pathToString( filePath ) );
        return false;
    }

    for ( const auto& v : data )
    {
        file << v.x << ", " << v.y << ", " << v.z << '\n';
    }

    file.close();
    return true;
}

MR::Expected<void> exportTrimline(
    const std::shared_ptr<DataModel::PrintableModel>& printableModel, const StageAndJaw& stageAndJaw,
    const std::filesystem::path& trimlinePath, const bool projectSplineTrimlineOntoMesh )
{
    const bool useSplinesTrimlineInterpolation =
        MLHelpers::getConfig<bool, "technical.Export.TrimlineOptions.UseSplinesTrimlineInterpolation">();

    MR::Expected<MR::Polyline3> trimlineAsPolyline;
    if ( useSplinesTrimlineInterpolation )
    {
        auto splineContour = TrimlineExportUtils::makeExportedTrimlineBySpline(
            printableModel->getTrimlinePoints(), *printableModel->meshPtr(),
            TrimlineExportUtils::getPrintableModelAllowedRegionForTrimline( printableModel ),
            projectSplineTrimlineOntoMesh );

        MR::Polyline3 poly;
        poly.addFromPoints( splineContour.contour.data(), splineContour.contour.size() );
        trimlineAsPolyline = poly;
    }
    else
    {
        // use SurfacePath
        trimlineAsPolyline = TrimlineExportUtils::makeExportedTrimlineBySurfacePath(
            printableModel->getTrimline(), *printableModel->meshPtr() );
    }

    if ( !trimlineAsPolyline )
    {
        std::string error = fmt::format(
            "Failed to build trimline for export; stageIndex: {}, jawType: {}, use splines: {}, error: {}",
            stageAndJaw.stageIndex, toString( stageAndJaw.jawType ), useSplinesTrimlineInterpolation,
            trimlineAsPolyline.error() );
        return MR::unexpected( std::move( error ) );
    }

    return MR::LinesSave::toPts( *trimlineAsPolyline, trimlinePath );
}

MR::Expected<void> exportTrimlinePointsWithNormals(
    const std::shared_ptr<DataModel::PrintableModel>& printableModel, const StageAndJaw& stageAndJaw,
    const std::filesystem::path& trimlinePath, const int normalAveragingHops )
{
    const bool useSplinesTrimlineInterpolation =
        MLHelpers::getConfig<bool, "technical.Export.TrimlineOptions.UseSplinesTrimlineInterpolation">();

    MR::Expected<MR::Polyline3> trimlineAsPolylineOnSurface;
    const MR::FaceBitSet& allowedRegion =
        TrimlineExportUtils::getPrintableModelAllowedRegionForTrimline( printableModel );
    if ( useSplinesTrimlineInterpolation )
    {
        auto splineContour = TrimlineExportUtils::makeExportedTrimlineBySpline(
            printableModel->getTrimlinePoints(), *printableModel->meshPtr(), allowedRegion, true );

        MR::Polyline3 poly;
        poly.addFromPoints( splineContour.contour.data(), splineContour.contour.size() );
        trimlineAsPolylineOnSurface = poly;
    }
    else
    {
        trimlineAsPolylineOnSurface = TrimlineExportUtils::makeExportedTrimlineBySurfacePath(
            printableModel->getTrimline(), *printableModel->meshPtr() );
    }

    if ( !trimlineAsPolylineOnSurface )
    {
        std::string error = fmt::format(
            "Failed to build trimline for export; stageIndex: {}, jawType: {}, use splines: {}, error: {}",
            stageAndJaw.stageIndex, toString( stageAndJaw.jawType ), useSplinesTrimlineInterpolation,
            trimlineAsPolylineOnSurface.error() );
        return MR::unexpected( std::move( error ) );
    }

    const auto trimlinePointsWithNormals = TrimlineExportUtils::computeTrimlineNormals(
        *printableModel->meshPtr(), trimlineAsPolylineOnSurface.value(), allowedRegion, normalAveragingHops );
    if ( !trimlinePointsWithNormals )
    {
        return MR::unexpected( trimlinePointsWithNormals.error() );
    }

    // EK: maybe use MR::PointsSave::toAsc()
    return MR::PointsSave::toXyzn( trimlinePointsWithNormals.value(), trimlinePath );
}

struct StageTransform
{
    int index = -1;
    MR::AffineXf3f xf;
    MLHELPERS_REFLECTED(("Index", index)("Xf", xf))
};

struct ToothTransforms
{
    ToothID tid;
    std::vector<StageTransform> stages;
    std::string strategy;
    MLHELPERS_REFLECTED(("Tid", tid)("Stages", stages)("Strategy", strategy))
};

struct TeethOffsetTable
{
    int stageIndex = -1;
    std::string mode;
    DentalContainer<XfUtils::TransformValues> deltaTransforms;
    MLHELPERS_REFLECTED(("StageIndex", stageIndex)("DeltaTransforms", deltaTransforms)("Mode", mode))
};

struct IpContact
{
    DataModel::ToothPairId tids;
    float distance = 0.f;
    MLHELPERS_REFLECTED(("Tids", tids)("Distance", distance))
};

struct IpContacts
{
    int stageIndex = -1;
    std::vector<IpContact> contacts;
    MLHELPERS_REFLECTED(("StageIndex", stageIndex)("Contacts", contacts))
};

struct Metadata
{
    std::string customer = "Unknown";
    int numStages = -1;
    std::string toothNumberingSystem = "FDI";
    MLHELPERS_REFLECTED(("Customer", customer)("NumStages", numStages)("ToothNumberingSystem", toothNumberingSystem))
};

struct ExportData
{
    std::string caseName; // EK: it was named "caseId" before
    std::vector<ToothTransforms> teethTransforms;
    std::vector<TeethOffsetTable> offsetTables;
    std::vector<IpContacts> ipContacts;
    DataModel::TreatmentPlanStrategy treatmentPlanStrategy;
    std::map<JawType, MR::AffineXf3f> articulation;
    Metadata metadata;
    std::vector<ModelDescription> modelDescriptions;
    SplitUpModelsDescriptions splitUpModelsDescriptions;
    MLHELPERS_REFLECTED(("CaseId", caseName) // EK: maybe rename
        ("TeethTransforms", teethTransforms)
        ("OffsetTables", offsetTables)
        ("IpContacts", ipContacts)
        ("TreatmentPlanStrategy",treatmentPlanStrategy)
        ("Articulation", articulation)
        ("Metadata", metadata)
        ("ModelDescriptions", modelDescriptions)
        ("SplitUpModelsDescriptions", splitUpModelsDescriptions))
};

std::vector<ToothTransforms> exportToothTransforms( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::vector<ToothTransforms> teethTransforms;
    for ( const auto& tooth : getTeethForExport( jawPair ) )
    {
        ToothTransforms toothTransforms;
        toothTransforms.tid = tooth.id();
        toothTransforms.strategy = ( *tooth )->getStages().getStrategy();
        for ( int stageIndex = DataModel::StageController::instance().getInitial().index;
              stageIndex <= DataModel::StageController::instance().getFinal( tooth.id().jawType() ).index;
              ++stageIndex )
        {
            StageTransform stageTransform;
            stageTransform.index = stageIndex;
            stageTransform.xf = DataModel::calcToothStageTransform( *tooth, stageIndex );
            toothTransforms.stages.push_back( stageTransform );
        }
        teethTransforms.push_back( toothTransforms );
    }
    return teethTransforms;
}

std::vector<TeethOffsetTable> exportOffsetTables(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ExportJsonContext& ctx )
{
    std::vector<TeethOffsetTable> movementTables;
    for ( int stageIndex = DataModel::StageController::instance().getInitial().index;
          stageIndex <= DataModel::StageController::instance().getFinal().index; ++stageIndex )
    {
        TeethOffsetTable movementTable;
        movementTable.stageIndex = stageIndex;
        movementTable.mode = TeethTransforms::modeToText( ctx.toothTransformDeltaMode );
        for ( const auto& tid : getTeethIdsForExport( jawPair ) )
        {
            movementTable.deltaTransforms[tid] =
                TeethTransforms::getToothDeltaTransform( jawPair, tid, ctx.toothTransformDeltaMode );
        }
        movementTables.push_back( movementTable );
    }
    return movementTables;
}

std::vector<IpContacts> exportIpContacts( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::vector<IpContacts> stagesIpContacts;
    for ( int stageIndex = DataModel::StageController::instance().getInitial().index;
          stageIndex <= DataModel::StageController::instance().getFinal().index; ++stageIndex )
    {
        IpContacts ipContacts;
        ipContacts.stageIndex = stageIndex;
        // Contacts are per-stage, so use teeth/pontics present on this stage; transforms must also
        // cover pontics (ExactToothType::Any), otherwise pontic contacts would be dropped.
        const auto teethContacts = TeethContacts::calculateTeethContacts(
            getTeethPresentedForExport( jawPair, stageIndex ),
            DataModel::calcTeethStageTransform( jawPair, stageIndex, JawType::Unknown, DataModel::ExactToothType::Any ),
            TeethContacts::ContactMeasurer::onStage( *jawPair, stageIndex ) );
        for ( const auto& toothContact : teethContacts )
        {
            if ( *toothContact )
            {
                ipContacts.contacts.emplace_back(
                    IpContact{ ( *toothContact )->toothPair, ( *toothContact )->distance } );
            }
        }
        stagesIpContacts.push_back( ipContacts );
    }
    return stagesIpContacts;
}

MR::Expected<void> exportJson(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::filesystem::path& jsonPath,
    const ExportJsonContext& ctx )
{
    ExportData exportData;
    exportData.caseName = DataModel::Case::instance().getCaseName();
    exportData.teethTransforms = exportToothTransforms( jawPair );
    exportData.offsetTables = exportOffsetTables( jawPair, ctx );
    exportData.ipContacts = exportIpContacts( jawPair );
    exportData.treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    for ( const auto jawType : { JawType::Lower, JawType::Upper } )
    {
        exportData.articulation[jawType] =
            DataModel::getJawLocalBasisToGlobalFacialOcclusalBasisTransform( jawPair, jawType );
    }
    exportData.metadata.numStages = DataModel::StageController::instance().count();
    exportData.modelDescriptions = ctx.modelDescriptions;
    exportData.splitUpModelsDescriptions = ctx.splitUpModelsDescriptions;
    if ( !saveJson( MLHelpers::JsonReflection::serializeObject( exportData ), jsonPath ) )
    {
        std::string error = fmt::format(
            "Failed to save json; path: {}, case name: {}", PathUtils::pathToString( jsonPath ), exportData.caseName );
        return MR::unexpected( std::move( error ) );
    }
    return {};
}

} // namespace CaseExport
