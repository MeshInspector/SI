#pragma once

#include "DataModelUtils/LocalStorage.h"

#include "DataModel/PrintableModel.h"
#include "DataModel/StageAndJaw.h"

#include "MRMesh/MRMeshFwd.h"

namespace DataModel
{
class Aligner;
class JawPair;
class PrintableMatrix;
class PrintableModel;
} // namespace DataModel

// Use only not in main thread !!!

class ExportDataStorage
{
public:
    // `internalCache` saves PrintableModel as .mrmesh (topology-preserving) so face IDs
    // survive the round-trip and the saved region bitsets stay aligned with the loaded mesh.
    // User-export storage keeps the configured extension.
    ExportDataStorage( std::unique_ptr<iExternalStorage>&& externalStorage, bool internalCache = false );
    ~ExportDataStorage() = default;
    ExportDataStorage( const ExportDataStorage& ) = delete;
    ExportDataStorage& operator=( const ExportDataStorage& ) = delete;
    ExportDataStorage( ExportDataStorage&& ) = delete;
    ExportDataStorage& operator=( ExportDataStorage&& ) = delete;

    // --------------------------------------------------------------------------------------------

    [[nodiscard]] MR::Expected<void> movePrintableModelToStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair,
        const std::shared_ptr<DataModel::PrintableModel>& printableModel );
    [[nodiscard]] MR::Expected<void> moveAlignerToStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Aligner>& aligner );
    [[nodiscard]] MR::Expected<void> movePrintableMatrixToStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair,
        const std::shared_ptr<DataModel::PrintableMatrix>& printableMatrix );

    // --------------------------------------------------------------------------------------------

    [[nodiscard]] MR::Expected<std::shared_ptr<DataModel::PrintableModel>> movePrintableModelFromStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair );
    [[nodiscard]] MR::Expected<std::shared_ptr<DataModel::Aligner>> moveAlignerFromStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair );
    [[nodiscard]] MR::Expected<std::shared_ptr<DataModel::PrintableMatrix>> movePrintableMatrixFromStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair );

    // --------------------------------------------------------------------------------------------

    [[nodiscard]] MR::Expected<void> moveMeshToStorageAndForget(
        const MR::Mesh& mesh, const MR::AffineXf3f& xf, const std::string& name );

    // --------------------------------------------------------------------------------------------

    bool hasPrintableModelInStorage( const StageAndJaw& stageAndJaw );
    bool hasAlignerInStorage( const StageAndJaw& stageAndJaw );
    bool hasPrintableMatrixInStorage( const StageAndJaw& stageAndJaw );

    // --------------------------------------------------------------------------------------------

    void deleteDataInStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair );
    void forgetDataInStorage(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair );

    LocalStorage& getLocalStorage() { return localStorage_; }
private:
    struct UnexportedData
    {
        bool hasPrintableModel = false;
        MR::AffineXf3f printableModelXf;
        bool hasPrintableModelFillers = false;
        DataModel::PrintableModelType printableModelType = DataModel::PrintableModelType::Default;
        bool hasPrintableModelLabelOnGingiva = false;
        bool hasPrintableModelLabelOnTooth = false;
        bool hasPrintableModelFixtureBase = false;
        DataModel::PrintableModelRegions printableModelRegions;

        bool hasPrintableMatrix = false;
        MR::AffineXf3f printableMatrixXf;
        // TODO: check maybe store other data as for PrintableModel

        bool hasAligner = false;
        MR::AffineXf3f alignerXf;
    };

    std::string printableModelCacheFileName_(
        const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
        const std::shared_ptr<DataModel::JawPair>& jawPair ) const;

    LocalStorage localStorage_;
    std::unordered_map<StageAndJaw, UnexportedData> storedData_;
    std::mutex storedDataMutex_;
    bool internalCache_ = false;
};
