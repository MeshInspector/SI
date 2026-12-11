#include "ExportDataStorage.h"

#include "ExportFilesNaming.h"

#include "DentalGeometry/AlignerUtils.h"
#include "DentalGeometry/CaseExport.h"
#include "DentalGeometry/PrintableModelUtils.h"

#include "DataModel/Aligner.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/PrintableMatrix.h"
#include "DataModel/PrintableModel.h"

#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshSave.h"
#include "MRViewer/MRCommandLoop.h"

static std::unique_ptr<std::filesystem::path, void ( * )( std::filesystem::path* )> makeAutoDeletePath(
    std::optional<std::filesystem::path> p )
{
    return {
        p ? new std::filesystem::path( std::move( *p ) ) : nullptr, []( std::filesystem::path* pp ) noexcept
        {
            if ( pp )
            {
                std::error_code ec;
                std::filesystem::remove( *pp, ec );
                delete pp;
            }
        } };
}

ExportDataStorage::ExportDataStorage( std::unique_ptr<iExternalStorage>&& externalStorage, bool internalCache )
  : localStorage_( std::move( externalStorage ) ), internalCache_( internalCache )
{}

std::string ExportDataStorage::printableModelCacheFileName_(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair ) const
{
    auto name = CaseExport::makePrintableModelExportFileName( prefixTemplate, stageAndJaw, jawPair );
    // Cache uses .mrmesh (preserves face IDs across save/load); STL can drop degenerate
    // triangles and shift the face-id space, misaligning the saved region bitsets.
    if ( !internalCache_ )
        return name;
    return std::filesystem::path( name ).replace_extension( ".mrmesh" ).string();
}

MR::Expected<void> ExportDataStorage::movePrintableModelToStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const std::shared_ptr<DataModel::PrintableModel>& printableModel )
{
    const auto printableModelFileName = printableModelCacheFileName_( prefixTemplate, stageAndJaw, jawPair );
    const auto localPath = localStorage_.getFolderPath() / printableModelFileName;

    // Compact mesh + region face IDs to match what is written on disk.
    auto [packedMesh, packedRegions] = printableModel->makePackedCopy();

    const auto savingResult = MR::MeshSave::toAnySupportedFormat( packedMesh, localPath );
    if ( !savingResult.has_value() )
    {
        std::string error = fmt::format(
            "Failed to save mesh; path: {}, error: {}", PathUtils::pathToString( localPath ), savingResult.error() );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }

    const MR::Expected<void> indexingResult = localStorage_.indexStoredFile( printableModelFileName );
    if ( indexingResult.has_value() )
    {
        std::lock_guard<std::mutex> lock( storedDataMutex_ );
        auto& storedData = storedData_[stageAndJaw];
        storedData.printableModelXf = printableModel->xf();
        storedData.printableModelType = printableModel->getModelType();
        storedData.hasPrintableModelLabelOnGingiva = printableModel->hasLabelOnGingiva();
        storedData.hasPrintableModelLabelOnTooth = printableModel->hasLabelOnTooth();
        storedData.hasPrintableModelFixtureBase = printableModel->hasFixtureBase();
        storedData.hasPrintableModelFillers = printableModel->hasFillers();
        storedData.printableModelRegions = std::move( packedRegions );
        storedData.hasPrintableModel = true;
    }

    return indexingResult;
}

MR::Expected<void> ExportDataStorage::moveAlignerToStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Aligner>& aligner )
{
    const auto alignerFileName = CaseExport::makeAlignerExportFileName( prefixTemplate, stageAndJaw, jawPair );
    const auto savingResult =
        MR::MeshSave::toAnySupportedFormat( *aligner->meshPtr(), localStorage_.getFolderPath() / alignerFileName );
    if ( !savingResult.has_value() )
    {
        std::string error = fmt::format(
            "Failed to save mesh; path: {}, error: {}",
            PathUtils::pathToString( localStorage_.getFolderPath() / alignerFileName ), savingResult.error() );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }

    const MR::Expected<void> indexingResult = localStorage_.indexStoredFile( alignerFileName );
    if ( indexingResult.has_value() )
    {
        std::lock_guard<std::mutex> lock( storedDataMutex_ );
        auto& storedData = storedData_[stageAndJaw];
        storedData.alignerXf = aligner->xf();
        storedData.hasAligner = true;
    }

    return indexingResult;
}

MR::Expected<void> ExportDataStorage::movePrintableMatrixToStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair,
    const std::shared_ptr<DataModel::PrintableMatrix>& printableMatrix )
{
    const auto matrixFileName = CaseExport::makePrintableMatrixExportFileName( prefixTemplate, stageAndJaw, jawPair );
    const auto savingResult = MR::MeshSave::toAnySupportedFormat(
        *printableMatrix->meshPtr(), localStorage_.getFolderPath() / matrixFileName );
    if ( !savingResult.has_value() )
    {
        std::string error = fmt::format(
            "Failed to save mesh; path: {}, error: {}",
            PathUtils::pathToString( localStorage_.getFolderPath() / matrixFileName ), savingResult.error() );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }

    const MR::Expected<void> indexingResult = localStorage_.indexStoredFile( matrixFileName );
    if ( indexingResult.has_value() )
    {
        std::lock_guard<std::mutex> lock( storedDataMutex_ );
        auto& storedData = storedData_[stageAndJaw];
        storedData.printableMatrixXf = printableMatrix->xf();
        storedData.hasPrintableMatrix = true;
    }

    return indexingResult;
}

// ------------------------------------------------------------------------------------------------

MR::Expected<std::shared_ptr<DataModel::PrintableModel>> ExportDataStorage::movePrintableModelFromStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );
    if ( !storedData_.contains( stageAndJaw ) || !storedData_[stageAndJaw].hasPrintableModel )
    {
        std::string error = fmt::format(
            "No printable model was stored; jawType: {}, stageIndex: {}", toString( stageAndJaw.jawType ),
            stageAndJaw.stageIndex );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }
    auto& storedData = storedData_[stageAndJaw];
    storedData.hasPrintableModel = false;
    const auto printableModelFileName = printableModelCacheFileName_( prefixTemplate, stageAndJaw, jawPair );

    const auto localPathExp = localStorage_.freeStoredFile( printableModelFileName );
    if ( !localPathExp.has_value() )
    {
        return MR::unexpected( localPathExp.error() );
    }
    const auto localPath = makeAutoDeletePath( localPathExp.value() );

    std::shared_ptr<MR::Mesh> mesh;
    auto meshExp = MR::MeshLoad::fromAnySupportedFormat( *localPath );
    if ( meshExp )
    {
        mesh = std::make_shared<MR::Mesh>( std::move( *meshExp ) );
    }
    else
    {
        const std::string error = fmt::format(
            "Failed to load printable model mesh from file; path: {}, error: {}", localPath->string(),
            meshExp.error() );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    auto printableModel = std::make_shared<DataModel::PrintableModel>();
    printableModel->setMesh( std::move( mesh ) );
    printableModel->setXf( storedData.printableModelXf );
    printableModel->setModelType( storedData.printableModelType );
    printableModel->setHasLabelOnGingiva( storedData.hasPrintableModelLabelOnGingiva );
    printableModel->setHasLabelOnTooth( storedData.hasPrintableModelLabelOnTooth );
    printableModel->setHasFixtureBase( storedData.hasPrintableModelFixtureBase );
    printableModel->setHasFillers( storedData.hasPrintableModelFillers );
    printableModel->setRegions( storedData.printableModelRegions );

    return printableModel;
}

MR::Expected<std::shared_ptr<DataModel::Aligner>> ExportDataStorage::moveAlignerFromStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );
    if ( !storedData_.contains( stageAndJaw ) || !storedData_[stageAndJaw].hasAligner )
    {
        std::string error = fmt::format(
            "No aligner was stored; jawType: {}, stageIndex: {}", toString( stageAndJaw.jawType ),
            stageAndJaw.stageIndex );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }
    auto& storedData = storedData_[stageAndJaw];

    storedData.hasAligner = false;
    const auto alignerFileName = CaseExport::makeAlignerExportFileName( prefixTemplate, stageAndJaw, jawPair );
    const auto localPathExp = localStorage_.freeStoredFile( alignerFileName );
    if ( !localPathExp.has_value() )
    {
        return MR::unexpected( localPathExp.error() );
    }
    const auto localPath = makeAutoDeletePath( localPathExp.value() );

    std::shared_ptr<MR::Mesh> mesh;
    auto meshExp = MR::MeshLoad::fromAnySupportedFormat( *localPath );
    if ( meshExp )
    {
        mesh = std::make_shared<MR::Mesh>( std::move( *meshExp ) );
    }
    else
    {
        const std::string error = fmt::format(
            "Failed to load aligner mesh from file; path: {}, error: {}", localPath->string(), meshExp.error() );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    auto aligner = std::make_shared<DataModel::Aligner>();
    aligner->setMesh( std::move( mesh ) );
    aligner->setXf( storedData.alignerXf );
    return aligner;
}

MR::Expected<std::shared_ptr<DataModel::PrintableMatrix>> ExportDataStorage::movePrintableMatrixFromStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );
    if ( !storedData_.contains( stageAndJaw ) || !storedData_[stageAndJaw].hasPrintableMatrix )
    {
        std::string error = fmt::format(
            "No printable matrix was stored; jawType: {}, stageIndex: {}", toString( stageAndJaw.jawType ),
            stageAndJaw.stageIndex );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }
    auto& storedData = storedData_[stageAndJaw];

    storedData.hasPrintableMatrix = false;
    const auto matrixFileName = CaseExport::makePrintableMatrixExportFileName( prefixTemplate, stageAndJaw, jawPair );
    const auto localPathExp = localStorage_.freeStoredFile( matrixFileName );
    if ( !localPathExp.has_value() )
    {
        return MR::unexpected( localPathExp.error() );
    }
    const auto localPath = makeAutoDeletePath( localPathExp.value() );

    std::shared_ptr<MR::Mesh> mesh;
    auto meshExp = MR::MeshLoad::fromAnySupportedFormat( *localPath );
    if ( meshExp )
    {
        mesh = std::make_shared<MR::Mesh>( std::move( *meshExp ) );
    }
    else
    {
        const std::string error = fmt::format(
            "Failed to load printable matrix mesh from file; path: {}, error: {}", localPath->string(),
            meshExp.error() );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    auto printableMatrix = std::make_shared<DataModel::PrintableMatrix>();
    printableMatrix->setMesh( std::move( mesh ) );
    printableMatrix->setXf( storedData.printableMatrixXf );
    return printableMatrix;
}

// ------------------------------------------------------------------------------------------------

MR::Expected<void> ExportDataStorage::moveMeshToStorageAndForget(
    const MR::Mesh& mesh, const MR::AffineXf3f& xf, const std::string& name )
{
    MR::AffineXf3d xfd = MR::AffineXf3d( xf );
    const std::filesystem::path meshFilePath = localStorage_.getFolderPath() / name;
    const auto savingResult = MR::MeshSave::toAnySupportedFormat( mesh, meshFilePath, MR::SaveSettings{ .xf = &xfd } );
    if ( !savingResult.has_value() )
    {
        std::string error = fmt::format(
            "Failed to save mesh; path: {}, error: {}", PathUtils::pathToString( meshFilePath ), savingResult.error() );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }
    const MR::Expected<void> indexingResult = localStorage_.indexStoredFile( name );
    if ( !indexingResult.has_value() )
    {
        return indexingResult;
    }
    localStorage_.forgetStoredFile( name );
    return {};
}

void ExportDataStorage::deleteDataInStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );

    if ( !storedData_.contains( stageAndJaw ) )
        return;

    if ( storedData_[stageAndJaw].hasPrintableModel )
    {
        storedData_[stageAndJaw].hasPrintableModel = false;
        const auto printableModelFileName = printableModelCacheFileName_( prefixTemplate, stageAndJaw, jawPair );
        localStorage_.deleteStoredFile( printableModelFileName );
    }

    if ( storedData_[stageAndJaw].hasAligner )
    {
        storedData_[stageAndJaw].hasAligner = false;
        const auto alignerFileName = CaseExport::makeAlignerExportFileName( prefixTemplate, stageAndJaw, jawPair );
        localStorage_.deleteStoredFile( alignerFileName );
    }

    if ( storedData_[stageAndJaw].hasPrintableMatrix )
    {
        storedData_[stageAndJaw].hasPrintableMatrix = false;
        const auto matrixFileName =
            CaseExport::makePrintableMatrixExportFileName( prefixTemplate, stageAndJaw, jawPair );
        localStorage_.deleteStoredFile( matrixFileName );
    }
}

// ------------------------------------------------------------------------------------------------

bool ExportDataStorage::hasPrintableModelInStorage( const StageAndJaw& stageAndJaw )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );
    auto it = storedData_.find( stageAndJaw );
    if ( it != storedData_.end() )
    {
        return it->second.hasPrintableModel;
    }
    return false;
}

bool ExportDataStorage::hasAlignerInStorage( const StageAndJaw& stageAndJaw )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );
    auto it = storedData_.find( stageAndJaw );
    if ( it != storedData_.end() )
    {
        return it->second.hasAligner;
    }
    return false;
}

bool ExportDataStorage::hasPrintableMatrixInStorage( const StageAndJaw& stageAndJaw )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );
    auto it = storedData_.find( stageAndJaw );
    if ( it != storedData_.end() )
    {
        return it->second.hasPrintableMatrix;
    }
    return false;
}

// ------------------------------------------------------------------------------------------------

void ExportDataStorage::forgetDataInStorage(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::lock_guard<std::mutex> lock( storedDataMutex_ );
    auto it = storedData_.find( stageAndJaw );
    if ( it != storedData_.end() )
    {
        if ( it->second.hasPrintableModel )
        {
            const auto printableModelFileName = printableModelCacheFileName_( prefixTemplate, stageAndJaw, jawPair );
            localStorage_.forgetStoredFile( printableModelFileName );
        }

        if ( it->second.hasAligner )
        {
            const auto alignerFileName = CaseExport::makeAlignerExportFileName( prefixTemplate, stageAndJaw, jawPair );
            localStorage_.forgetStoredFile( alignerFileName );
        }

        if ( it->second.hasPrintableMatrix )
        {
            const auto matrixFileName =
                CaseExport::makePrintableMatrixExportFileName( prefixTemplate, stageAndJaw, jawPair );
            localStorage_.forgetStoredFile( matrixFileName );
        }

        storedData_.erase( it );
    }
}
