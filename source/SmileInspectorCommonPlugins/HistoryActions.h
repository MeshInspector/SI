#pragma once
#include "exports.h"

#include "DataModel/Arch.h"
#include "DataModel/Attachment.h"
#include "DataModel/GingivaType.h"
#include "DataModel/JawPair.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/RealGingivaTrimline.h"
#include "DataModel/ToothChart.h"

#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRChangeMeshDataAction.h"
#include "MRMesh/MRChangeSceneAction.h"
#include "MRMesh/MRHistoryAction.h"
#include "MRMesh/MRPartialChangeMeshAction.h"

#include <functional>
#include <optional>

namespace SI::HistoryActions
{

class PonticStagesChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API PonticStagesChanged( const DentalBitset& tids, bool needSaveNeghbours );

    virtual std::string name() const override;
    COREPLUGINS_API virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    // The setup the change was made on, by its uid: undone or redone after a switch of setups, the change goes to its
    // own setup, not to the active one. Null once the setup has left the case
    COREPLUGINS_API std::shared_ptr<DataModel::JawPair> jawPair_() const;
private:
    DentalBitset ponticAction_();
    const std::string jawPairUid_; // the active setup when the change was made
    DentalContainer<DataModel::ToothStages> ponticStages_;
    const bool needSaveNeighbours_ = false;
    DentalContainer<std::pair<ToothID, ToothID>> ponticNeighbours_;
};

class TeethFinalXfChanged : public PonticStagesChanged
{
public:
    COREPLUGINS_API TeethFinalXfChanged( const DentalBitset& tids = DentalBitset::Presets::allTeeth() );

    COREPLUGINS_API virtual std::string name() const override;
    COREPLUGINS_API virtual void action( Type ) override;
    [[nodiscard]] COREPLUGINS_API virtual size_t heapBytes() const override;
protected:
    // return changed ids
    COREPLUGINS_API virtual DentalBitset action_();

    DentalContainer<MR::AffineXf3f> transforms_;
};

class TeethXfChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API TeethXfChanged(
        const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
        const DentalContainer<MR::AffineXf3f>& teethXf );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth_;
    DentalContainer<MR::AffineXf3f> transforms_;
};

class TeethStagesChanged : public PonticStagesChanged
{
public:
    COREPLUGINS_API TeethStagesChanged( const DentalBitset& tids );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    DentalBitset action_();
    DentalContainer<DataModel::ToothStages> stages_;
};

// combo action when change stages in stage controller and teeth stages
class StagesAndTeethStagesChanged : public TeethStagesChanged
{
public:
    COREPLUGINS_API StagesAndTeethStagesChanged( const DentalBitset& tids );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    struct ControllerData
    {
        DataModel::StageID initial_;
        DataModel::StageID upperFinal_;
        DataModel::StageID lowerFinal_;
        DataModel::StageID active_;
    } data_;
};

class TeethStatusChanged : public PonticStagesChanged
{
public:
    COREPLUGINS_API TeethStatusChanged( const DentalBitset& tids );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    DentalContainer<ToothChartStatus> statuses_;
    DentalContainer<std::optional<DataModel::ToothChart::StatusData>> data_;
};

class IPRChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API IPRChanged();

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    // the setup active when the change was made, by its uid: undone after a switch of setups, the IPR goes back to it
    const std::string jawPairUid_;
    std::map<DataModel::ToothPairId, std::map<int, float>> IPRData_;
};

class ArchChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API ArchChanged(
        const std::shared_ptr<DataModel::Arch>& arch, const std::shared_ptr<IArchForm>& archForm )
      : arch_( arch ), archForm_( archForm->clone() )
    {}
    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;

    const std::shared_ptr<DataModel::Arch>& getArch() const { return arch_; }
private:
    std::shared_ptr<DataModel::Arch> arch_;
    std::shared_ptr<IArchForm> archForm_;
};

// SP:: Use this history action only for partial mesh change like sculpting
// This action automatically update and backup DentalMeshObject::DentalData in the objectMesh
// In case of full mesh rebuild (like remesh or veneer rebuild) use DentalMeshRebuild
class DentalMeshPartialChangeAndUpdateDentalDataWithBackup : public MR::HistoryAction
{
public:
    COREPLUGINS_API DentalMeshPartialChangeAndUpdateDentalDataWithBackup(
        const std::string& name, const std::shared_ptr<MR::ObjectMesh>& objectMesh, std::shared_ptr<MR::Mesh> newMesh );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    std::shared_ptr<DataModel::DentalMeshObject> dentalMeshObject_;
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> backup_;
    std::shared_ptr<MR::PartialChangeMeshAction> partialChangeMeshAction_;
};

// SP:: This action swap the mesh and backup DentalMeshObject::DentalData
// needDentalDataUpdate: allows to transfer DentalMeshObject::DentalData onto new mesh
// Use needDentalDataUpdate = true if all backup data can be automatically transfered by
// onGeometryChanged method in
class DentalMeshRebuild : public MR::HistoryAction
{
public:
    COREPLUGINS_API DentalMeshRebuild(
        const std::string& name, const std::shared_ptr<MR::ObjectMesh>& objectMesh, std::shared_ptr<MR::Mesh> newMesh,
        bool needDentalDataUpdate );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    std::shared_ptr<DataModel::DentalMeshObject> dentalMeshObject_;
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> backup_;
    std::shared_ptr<MR::ChangeMeshAction> changeMeshAction_;
};

class DentalObjectAddRemoveAction : public MR::ChangeSceneAction
{
public:
    COREPLUGINS_API DentalObjectAddRemoveAction(
        const std::string& name, const std::shared_ptr<DataModel::DentalMeshObject>& object,
        MR::ChangeSceneAction::Type changeType );

    virtual void action( MR::HistoryAction::Type type ) override;
private:
    const MR::ChangeSceneAction::Type changeType_;
    std::shared_ptr<DataModel::DentalMeshObject> dentalObj_;
};

// Undo/redo of Attachment::setAvailabilityRange().
class AttachmentAvailabilityRangeChanged : public MR::HistoryAction
{
public:
    // `rangeBefore` is restored on undo; by default the range the attachment has now.
    COREPLUGINS_API AttachmentAvailabilityRangeChanged(
        const std::string& name, const std::shared_ptr<DataModel::Attachment>& attachment,
        std::optional<DataModel::Attachment::AvailabilityRange> rangeBefore = {} );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::shared_ptr<DataModel::Attachment> attachment_;
    DataModel::Attachment::AvailabilityRange range_;
};

// Undo/redo of Attachment::setCheckExceptions() on several attachments at once; constructed before the change.
class AttachmentCheckExceptionsChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API AttachmentCheckExceptionsChanged(
        const std::string& name, const std::vector<std::shared_ptr<DataModel::Attachment>>& attachments );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::vector<std::pair<std::shared_ptr<DataModel::Attachment>, DataModel::AttachmentCheckExceptions>> exceptions_;
};

// Undo/redo of DataModel::setJawGingivaType(); constructed before the change.
class JawGingivaTypeChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API JawGingivaTypeChanged(
        const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::weak_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_ = JawType::Unknown;
    DataModel::GingivaType gingivaType_ = DataModel::GingivaType::FakeGingiva;
};

// Undo/redo of DataModel::addRealGingiva() / removeRealGingiva(); constructed before the change.
class RealGingivaReplaced : public MR::HistoryAction
{
public:
    COREPLUGINS_API RealGingivaReplaced(
        const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::weak_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_ = JawType::Unknown;
    // the jaw's other real gingiva, the one the action puts back; none for a jaw that had none
    std::shared_ptr<DataModel::RealGingiva> realGingiva_;
};

// Undo/redo of DataModel::setGingivaBase(); given the base it puts back, since an edit is applied live first.
class JawGingivaBaseChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API JawGingivaBaseChanged(
        const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
        const DataModel::GingivaBaseSettings& otherBase );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::weak_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_ = JawType::Unknown;
    DataModel::GingivaBaseSettings otherBase_;
};

// Undo/redo of DataModel::setZeroStageGeometry(); constructed before the change.
class ZeroStageGeometryChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API ZeroStageGeometryChanged(
        const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::weak_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_ = JawType::Unknown;
    DataModel::RealGingivaGeometry otherGeometry_;
};

// Undo/redo of DataModel::setRealGingivaDeformerType(); constructed before the change.
class RealGingivaDeformerTypeChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API RealGingivaDeformerTypeChanged(
        const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::weak_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_ = JawType::Unknown;
    DataModel::GingivaDeformerType deformerType_ = DataModel::GingivaDeformerType::Static;
};

// Undo/redo of DataModel::setRealGingivaDeformerParams(); constructed before the change.
class RealGingivaDeformerParamsChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API RealGingivaDeformerParamsChanged(
        const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::weak_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_ = JawType::Unknown;
    DataModel::DeformerParams deformerParams_;
};

// Undo/redo of DataModel::setRealGingivaTrimline(); constructed before the change.
class RealGingivaTrimlineChanged : public MR::HistoryAction
{
public:
    COREPLUGINS_API RealGingivaTrimlineChanged(
        const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
private:
    std::string name_;
    std::weak_ptr<DataModel::JawPair> jawPair_;
    JawType jawType_ = JawType::Unknown;
    // the line the action puts back; none for a scan that had none
    std::optional<DataModel::RealGingivaTrimline> trimline_;
};

// Switches the jaw's gingiva model with a step of the history; nothing when it already has that model.
COREPLUGINS_API void setJawGingivaTypeWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, DataModel::GingivaType gingivaType,
    const std::string& historyName );

// Switches the deformer of the jaw's real gingiva with a step of the history; nothing when it already has that one.
COREPLUGINS_API void setRealGingivaDeformerTypeWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, DataModel::GingivaDeformerType deformerType,
    const std::string& historyName );

// Puts the cutting line on the jaw's gingiva scan with a step of the history; nothing when it already has that line.
COREPLUGINS_API void setRealGingivaTrimlineWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
    std::optional<DataModel::RealGingivaTrimline> trimline, const std::string& historyName );

// Retunes the deformer of the jaw's real gingiva with a step of the history; nothing when it already has that tuning.
COREPLUGINS_API void setRealGingivaDeformerParamsWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
    const DataModel::DeformerParams& deformerParams, const std::string& historyName );

// SP:: Use this history action only for partial mesh change like sculpting
// This action automatically update dental data in the objectMesh
class DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup : public MR::HistoryAction
{
public:
    COREPLUGINS_API DentalMeshDataPartialChangeAndUpdateDentalDataWithBackup(
        const std::string& name, const std::shared_ptr<MR::ObjectMesh>& objectMesh, MR::ObjectMeshData&& newMeshData );

    virtual std::string name() const override;
    virtual void action( Type ) override;
    [[nodiscard]] virtual size_t heapBytes() const override;
protected:
    std::shared_ptr<DataModel::DentalMeshObject> dentalMeshObject_;
    std::shared_ptr<DataModel::DentalMeshObject::DentalData> backup_;
    std::shared_ptr<MR::PartialChangeMeshDataAction> partialChangeMeshDataAction_;
};

// ToothChartUtils::changeToothStatus with its undo, recorded before change
COREPLUGINS_API void changeToothStatusWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothChartStatus statusNew,
    const std::optional<DataModel::ToothChart::StatusData>& data,
    std::function<void( ToothID, ToothChartStatus, ToothChartStatus )> onStatusChangeCallback = {} );

// ToothChartUtils::correctExtractedOnStageTeethStatus with its undo, recorded before change
COREPLUGINS_API void correctExtractedOnStageTeethStatusWithHistory(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int newFinalStageIdx );

} // namespace SI::HistoryActions
