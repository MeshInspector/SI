#pragma once
#include "exports.h"

#include "DentalBitset.h"
#include "DentalMeshObject.h"
#include "GingivaType.h"
#include "JawType.h"
#include "StageController.h"
#include "ToothChart.h"

#include <boost/signals2/signal.hpp>

#include <functional>

namespace DataModel
{
class Attachment;
class JawPair;
} // namespace DataModel

namespace MR
{
class Object;
}

class Event
{
public:
    // do not forget to add the name of the event type to the getName() function
    enum class Type
    {
        Undefined, // Unknown event. Can be used to iterate by events.
        CasePreload, // signal before open case (send cloudId)
        CaseOpened,
        CaseClosed,
        CasePostClosed,
        CaseSaved,
        ObjectAdded, // to DataModel
        ObjectRemoved, // from DataModel
        DentalGeometryChanged,
        DentalProtectedAreaChanged,
        JawPairChanged,
        JawTypeSelected,
        JawXfChanged,
        StageChanged,
        TeethXfChanged,
        PonticsXfChanged,
        TeethMeshChanged,
        TeethCrownChanged, // crown/root split (crownFaces) of some teeth changed; gingiva margins must be recomputed
        TeethStatusChanged,
        AttachmentXfChanged,
        AttachmentAvailabilityRangeChanged,
        TeethIPContactsChanged,
        TeethOcclusalContactsChanged,
        TeethStagingChanged,
        PonticsStagingChanged,
        ManualFillerChanged, // including added and removed
        IPR_Changed,
        AppFolderSynchronized, // send when app folder synchronized async in wasm
        GingivaTypeChanged, // a jaw switched between the gingiva models; data is EventDataGingivaTypeChanged
        RealGingivaChanged, // a jaw's real gingiva was put in, replaced or taken out, or its deformer switched; data
                            // is EventDataRealGingivaChanged
        GingivaBaseChanged, // the base a jaw's gingiva stands on was edited; data is EventDataGingivaBaseChanged
        RealGingivaTrimlineChanged, // the cutting line on a jaw's gingiva scan was put, moved or cleared; data is
                                    // EventDataRealGingivaTrimlineChanged
        AppInitialized, // send when app initialized and ready to work
        AccessTokenReceived, // send when access token received successfully (may be send in NOT main thread!!!)
        Authorized, // send when user authorized successfully and got permissions ( send only in main thread !!! )
        AuthorizationNetworkError, // send when authorization fails with a network error (send only in main thread !!!)
        ConfigParamsChanged, // send when changed app config parameters
        AnimationPosChanged,
        AnimationDataChanged,
        VirtualBiteJumpOnOff,
        WorkflowModeChanged, // teeth-editing workflow (FinalPosition/Staging) entered or left
        RevisionLockChanged, // a revision was locked or unlocked; data is EventDataRevisionLockChanged
        // the case let go of its objects (reset, reload, jaw pair deleted): whoever caches them must drop them,
        // or they stay alive on the cache's references alone
        SceneObjectsReleased,
        AttachmentChecksChanged, // the session settings of the attachment checks changed (AttachmentsCorrectness)
        Count // Last event. Must not be induced ever. Can be used only to iterate by events
    };

    DATAMODEL_API Event( const Type type = Type::Undefined, void* data = nullptr ) : type_( type ), data_( data ) {}
    DATAMODEL_API Type type() const { return type_; }
    DATAMODEL_API void* data() const { return data_; }
private:
    const Type type_;
    void* data_;
};

enum class EventSource
{
    App,
    Animation
};

struct EventDataCasePreload
{
    std::string cloudId;
};

struct EventDataObjectAdded
{
    std::shared_ptr<MR::Object> object;
};

struct EventDataObjectRemoved
{
    std::shared_ptr<MR::Object> object;
};

struct EventDataStageChanged
{
    DataModel::StageID oldStage;
};

struct EventDataTeethChanged
{
    DentalBitset toothIds;
};

struct EventDataGingivaTypeChanged
{
    JawType jawType;
    DataModel::GingivaType gingivaType;
};

struct EventDataRevisionLockChanged
{
    std::shared_ptr<DataModel::JawPair> jawPair; // which revision: a listener cares for the active one only
};

struct EventDataRealGingivaChanged
{
    JawType jawType;
    bool deformerOnly = false; // the same zero stage, carried onto the stages by another deformer
};

struct EventDataGingivaBaseChanged
{
    JawType jawType;
};

struct EventDataRealGingivaTrimlineChanged
{
    JawType jawType;
};

struct EventDataJawTypeSelected
{
    JawType jawType; // Unknown: both jaws
};

struct EventDataJawXfChanged
{
    JawType jawType;
};

struct EventDataAttachmentXfChanged
{
    std::shared_ptr<DataModel::Attachment> attachment;
};

struct EventDataAttachmentAvailbilityRangeChanged
{
    std::shared_ptr<DataModel::Attachment> attachment;
};

struct EventDataTeethStatusChanged
{
    DentalContainer<ToothChartStatus> oldStatuses;
    std::unordered_map<ToothID, DataModel::ToothChart::StatusData> oldData;
};

struct EventDataTeethContactChanged
{
    enum class ChangedType
    {
        Undefined,
        Xf,
        Mesh,
        IPR
    };

    ChangedType changedType = ChangedType::Undefined;
    DentalBitset toothIds;
};

struct EventDataDentalGeometryChanged
{
    DataModel::DentalMeshObject* dentalMeshObject;
};

struct EventDataDentalProtectedAreaChanged
{
    DataModel::DentalMeshObject* dentalMeshObject;
};

struct EventDataManualFillerChanged
{
    JawType jawType;
};

struct EventDataAppFolderSynchronized
{
    std::filesystem::path folder;
};

struct EventDataSource
{
    EventSource source = EventSource::App;
};
struct EventDataAnimation : public EventDataSource
{
    EventDataAnimation() { source = EventSource::Animation; }
    DentalBitset changedTeethIds;
    std::set<JawType> jawXfChanged;
    int currentStage = INT_MAX;
};

namespace DataModel
{

DATAMODEL_API boost::signals2::signal<void( const Event& )>& signal();

// Subscribes to ConfigParamsChanged alone, for a reader of a config value that outlives init()
DATAMODEL_API boost::signals2::connection onConfigParamsChanged( std::function<void()> handler );

} // namespace DataModel
