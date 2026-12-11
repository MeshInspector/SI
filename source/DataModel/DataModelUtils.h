#pragma once
#include "exports.h"

#include "Attachment.h"
#include "CaseObjects.h"
#include "DentalBitset.h"
#include "DentalContainer.h"
#include "Event.h"
#include "GingivaBaseSettings.h"
#include "GingivaType.h"
#include "JawQuadrant.h"
#include "JawType.h"
#include "Library.h"
#include "StageAndJaw.h"
#include "Tooth.h"
#include "ToothChart.h"
#include "ToothId.h"
#include "ToothStages.h"
#include "ToothStagesUtils.h"
#include "XfExtractor.h"

#include "Utils/CaseType.h"

#include "MRMesh/MRVector3.h"

#include <set>

namespace DataModel
{

class Crown;
class Crowns;
struct PrintableModelRegions;
enum class PrintableModelType;
class CTTeeth;
class CTTooth;
class FakeGingiva;
class Fillers;
class FillerData;
class Gingiva;
class GingivaScan;
class Jaw;
class JawPair;
class JawScan;
class Teeth;
class Tooth;
class OriginalScan;
class Arch;
class VeneerUnits;
class Veneer;
class VeneerMinimumThickness;
class SkullBone;
class SkullVoxels;
class Nightguard;
class Pontic;
class Pontics;
class PrintableModel;
class PrintableMatrix;

DATAMODEL_API bool isCaseOpened();
DATAMODEL_API bool isCaseOpenedFromCMS(); // case file downloaded from case management service
DATAMODEL_API bool isCaseLocked();
DATAMODEL_API std::vector<JawType> getActiveJawTypes();
DATAMODEL_API const std::shared_ptr<JawPair>& getActiveJawPair();
// For the UI: the case type of the active pair, Orthodontical while none is open
DATAMODEL_API Utils::CaseType getActiveCaseType();
DATAMODEL_API std::vector<std::shared_ptr<Jaw>> getActiveJaws();
DATAMODEL_API std::vector<std::shared_ptr<JawScan>> getActiveJawScans();

// returns a vector of JawType which is presented in current case
DATAMODEL_API std::vector<JawType> getJawTypes( const std::shared_ptr<JawPair>& jawPair );
// the jaws of this pair, upper first; getActiveJaws is this one asked about the case being worked on
DATAMODEL_API std::vector<std::shared_ptr<Jaw>> getJaws( const std::shared_ptr<JawPair>& jawPair );
// Jaws of the pair set to the given gingiva model.
DATAMODEL_API std::vector<JawType> getJawTypesWithGingivaType(
    const std::shared_ptr<JawPair>& jawPair, const GingivaType gingivaType );
// Switches the jaw's gingiva model and fires GingivaTypeChanged; which gingiva is shown is Visibility's to follow.
DATAMODEL_API void setJawGingivaType(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const GingivaType gingivaType );
// Sets the base the jaw's gingiva stands on and fires GingivaBaseChanged if that changes it.
DATAMODEL_API void setGingivaBase(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const GingivaBaseSettings& gingivaBase );
// Moves the base a fake gingiva of a case before version 8 kept to its jaw, unless the jaw has one; fires nothing.
DATAMODEL_API void takeDeprecatedGingivaBase( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
// Locks or unlocks the revision and fires RevisionLockChanged when that changes it: its editors close, or reopen
// in the way the lock allows. JawPair::lockRevision sets the flag alone, for a revision not in the scene yet.
DATAMODEL_API void lockRevision( const std::shared_ptr<JawPair>& jawPair, const bool lock );

// Whether the jaw was articulated; JawType::Unknown asks about the pair, which one articulated jaw makes
// true - it is moved against the other, and the automatic step moves the upper one alone
DATAMODEL_API bool isArticulated( const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );

// Records where the jaw stands now as its articulation
DATAMODEL_API void setArticulation( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API void switchJawPair( const int jawPairIndex );
DATAMODEL_API void updateJawsPos( bool cbctOn = false );
DATAMODEL_API MR::AffineXf3f getXfToCbctForJaw( JawType jaw );
// Bakes xf into the jaw's CT teeth as into its skull bone, wherever the CBCT transform takes xf.inverse()
DATAMODEL_API void transformCTTeeth(
    const std::shared_ptr<JawPair>& jawPair, JawType jawType, const MR::AffineXf3f& xf,
    std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions = nullptr );
// Whether the jaw has teeth or crowns: a bake of its scan alone leaves them, and the CT teeth must stay with them
DATAMODEL_API bool hasTeethOrCrowns( const std::shared_ptr<JawPair>& jawPair, JawType jawType );

template <typename ObjectT = MR::Object>
DATAMODEL_API std::vector<std::shared_ptr<ObjectT>> getSelectedObjects();
DATAMODEL_API std::vector<std::shared_ptr<MR::Object>> resetSelectedObjectsInTree();
class DATAMODEL_CLASS ResetSelectedObjectsGuard
{
public:
    DATAMODEL_API ResetSelectedObjectsGuard();
    DATAMODEL_API ~ResetSelectedObjectsGuard();
private:
    // used to save object selection when doing some operations - and restore the selection back after
    std::vector<std::shared_ptr<MR::Object>> savedSelection;
};

// stage indices at which an attachment adding volume to a tooth becomes available for the first time
DATAMODEL_API std::set<int> listStagesWithNewAdditiveAttachments(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );

DATAMODEL_API bool isCrownPresented( const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex );
// collect presented crowns from jawPair, by jawType. By default gives all presented crowns
DATAMODEL_API DentalContainer<std::shared_ptr<Crown>> getCrownsPresented(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType = JawType::Unknown );

DATAMODEL_API std::string crownObjectName( ToothID tid );
DATAMODEL_API std::string toothObjectName( ToothID tid );
DATAMODEL_API std::string ponticObjectName( ToothID tid );

/// Validate a sparse renumbering mapping before applying it.
/// mapping is indexed by the old ToothID; the value is the new ToothID.
/// Returns an error string on the first rule violation, or success for an empty mapping.
DATAMODEL_API MR::Expected<void> validateRenumbering(
    const std::shared_ptr<JawPair>& jawPair, const DentalContainer<ToothID>& mapping );

/// Apply a validated sparse renumbering to jawPair atomically.
/// Calls validateRenumbering internally; returns its error if validation fails.
DATAMODEL_API MR::Expected<void> renumberTeeth(
    const std::shared_ptr<JawPair>& jawPair, const DentalContainer<ToothID>& mapping );

// Return a tooth with the same parent then given on but with symmetrical toothId. For tooth No. 11, 21-th will be
// returned.
DATAMODEL_API std::shared_ptr<Tooth> getSymmetricalTooth( const std::shared_ptr<Tooth>& tooth );

// collect presented teeth from jawPair on stage, by jawType. By default gives all presented teeth on stage
// if stageIndex is INT_MAX return all teeth presented on all stages
DATAMODEL_API DentalContainer<std::shared_ptr<Tooth>> getTeethPresented(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType = JawType::Unknown,
    const ExactToothType toothType = ExactToothType::Tooth );

DATAMODEL_API ToothChartStatus getToothStatus( const std::shared_ptr<Tooth>& tooth );
DATAMODEL_API ToothChartStatus getToothStatus( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API std::optional<ToothChart::StatusData> getToothStatusData( const std::shared_ptr<Tooth>& tooth );
DATAMODEL_API std::optional<ToothChart::StatusData> getToothStatusData(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API void setToothStatus(
    const std::shared_ptr<Tooth>& tooth, const ToothChartStatus status,
    const std::optional<ToothChart::StatusData>& data = {} );
DATAMODEL_API void setToothStatus(
    const std::shared_ptr<JawPair>& jawPair, const ToothID fdi, const ToothChartStatus status,
    const std::optional<ToothChart::StatusData>& data = {} );
DATAMODEL_API void extractToothOnStage(
    const std::shared_ptr<JawPair>& jawPair, const ToothID fdi, const int stageIndex );
// return stage value if tooth eaxtracted
DATAMODEL_API std::optional<int> getToothExtractionStage( const std::shared_ptr<JawPair>& jawPair, const ToothID fdi );
// return true if tooth will be extacted after stage
DATAMODEL_API bool isToothWillBeExtracted(
    const std::shared_ptr<JawPair>& jawPair, const ToothID fdi, const int stage );
DATAMODEL_API DentalBitset getTeethIdsByStatus(
    const std::shared_ptr<JawPair>& jawPair, const ToothChartStatus status, const JawType jawType = JawType::Unknown,
    ExactToothType toothType = ExactToothType::Tooth );
// if stageIndex is INT_MAX return all teeth presented on all stages
DATAMODEL_API DentalBitset getTeethIdsPresented(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const JawType jawType = JawType::Unknown,
    const ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API DentalBitset getTeethIdsMovable(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown,
    ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API DentalBitset getTeethIdsMovableInFinePos(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown,
    ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API ToothID getNextToothIdByStatus(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const ToothChartStatus status,
    ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API ToothID getPrevToothIdByStatus(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const ToothChartStatus status,
    ExactToothType toothType = ExactToothType::Tooth );
// if stageIndex is INT_MAX use all teeth presented on all stages
DATAMODEL_API ToothID getNextToothPresentedId(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex,
    ExactToothType toothType = ExactToothType::Tooth );
// if stageIndex is INT_MAX use all teeth presented on all stages
DATAMODEL_API ToothID getPrevToothPresentedId(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex,
    ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API ToothID getNextToothId(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API ToothID getPrevToothId(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, ExactToothType toothType = ExactToothType::Tooth );

enum class OppositeNeighborsToInclude
{
    None, // do not include opposite teeth at all
    One, // include only 1 antagonist
    Three, // include antagonist and its two adjacent neighbors
    Five // include antagonist, its adjacent neighbors, and their adjacent neighbors
    // add more if needed
};

DATAMODEL_API DentalBitset getNeighborTeethIds(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIndex,
    OppositeNeighborsToInclude oppositeNeighborsToInclude = OppositeNeighborsToInclude::None,
    ExactToothType type = ExactToothType::Tooth );

// if stageIndex is INT_MAX return true if tooth presented on all stages
DATAMODEL_API bool isToothPresented( const std::shared_ptr<JawPair>& jawPair, const ToothID tid, const int stageIdx );
DATAMODEL_API std::optional<std::pair<int, int>> getToothPresenceStageRange(
    const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API bool isToothMovable( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API bool isToothMovableInFinePos( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );

DATAMODEL_API MR::Vector3f getReadMesialDirection( const std::shared_ptr<Tooth>& tooth );

DATAMODEL_API MR::Vector3f getJawOcclusalDirectionLocal(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API MR::Vector3f getJawFacialDirectionLocal( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API MR::Vector3f getJawOriginLocal( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API MR::Vector3f getJawOcclusalDirectionGlobal(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx,
    const bool withVirtualBiteJump );
DATAMODEL_API MR::Vector3f getJawFacialDirectionGlobal(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx,
    const bool withVirtualBiteJump );
DATAMODEL_API MR::Vector3f getJawOriginGlobal(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx,
    const bool withVirtualBiteJump );
// World axes ( X, Y, Z ) onto global ( lateral, facial, occlusal ) of config, and back
DATAMODEL_API MR::AffineXf3f getWorldBasisToGlobalFacialOcclusalBasisTransform();
DATAMODEL_API MR::AffineXf3f getGlobalFacialOcclusalBasisToWorldBasisTransform();
// World facial/occlusal basis ( facial -Y, occlusal +Z ) onto global ( facial, occlusal ) of config, and back
DATAMODEL_API MR::AffineXf3f getWorldFacialOcclusalBasisToGlobalFacialOcclusalBasisTransform();
DATAMODEL_API MR::AffineXf3f getGlobalFacialOcclusalBasisToWorldFacialOcclusalBasisTransform();
DATAMODEL_API MR::AffineXf3f getJawLocalBasisToGlobalFacialOcclusalBasisTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API MR::AffineXf3f getGlobalFacialOcclusalBasisToJawLocalBasisTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
// take into account virtual bite jump if calculated by default
DATAMODEL_API MR::AffineXf3f getJawTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx,
    const bool withVirtualBiteJump );
// convert to global facial occlusal basis: ( lateral, facial, occlusal ) of config
// take into account virtual bite jump
DATAMODEL_API MR::AffineXf3f getJawGlobalTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx,
    const bool withVirtualBiteJump );
// convert to world basis: X lateral, Y facial, Z occlusal of config
// take into account virtual bite jump
DATAMODEL_API MR::AffineXf3f getJawWorldTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx,
    const bool withVirtualBiteJump );
// convert to world facial/occlusal basis: facial -Y, occlusal +Z
// take into account virtual bite jump
DATAMODEL_API MR::AffineXf3f getJawWorldFacialOcclusalTransform(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx,
    const bool withVirtualBiteJump );

DATAMODEL_API MR::AffineXf3f getJawVirtualBiteXf(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const int stageIdx );

// Mode stored with jump (or read from its data on load); no jump gives config default
DATAMODEL_API VirtualBiteMode getVirtualBiteMode( const std::shared_ptr<JawPair>& jawPair );
// Whether mode keeps jump of intermediate stages; others keep final only
DATAMODEL_API bool hasVirtualBiteStages( const VirtualBiteMode mode );
// Whether jaws take jump now: it is shown, and in AfterFinal only on bite jump stage after final
DATAMODEL_API bool isVirtualBiteApplied( const std::shared_ptr<JawPair>& jawPair );
// AfterFinal shows jump as extra stage after final, there while jump is computed and shown
DATAMODEL_API bool hasBiteJumpStage( const std::shared_ptr<JawPair>& jawPair );
// Per-stage jump whose intermediate stages are not shown: reset by staging change or computed for other stages count
DATAMODEL_API bool isVirtualBiteStagesStale( const std::shared_ptr<JawPair>& jawPair );
// Whether bite jump moves jaw on any stage shown: identity entries (after reset, initial stage) and stale map do not
DATAMODEL_API bool hasVirtualBiteShift( const std::shared_ptr<JawPair>& jawPair );

// Bite jump of moving jaw on stage, decomposed along global axes of config: lateral, facial forward, occlusal
DATAMODEL_API XfUtils::TransformValues getVirtualBiteValues(
    const std::shared_ptr<JawPair>& jawPair, const int stageIdx );
// Writes it back as stored (pair frame, after articulation): final stage - final, other stage - its entry
DATAMODEL_API void setMovingJawVirtualBiteXf(
    const std::shared_ptr<JawPair>& jawPair, const int stageIdx, const MR::AffineXf3f& movingJawXf );
DATAMODEL_API void setVirtualBiteValues(
    const std::shared_ptr<JawPair>& jawPair, const int stageIdx, const XfUtils::TransformValues& values );

// Any basis given by its Y and Z directions and origin onto global facial, occlusal and zero
DATAMODEL_API MR::AffineXf3f getBasisToGlobalFacialOcclusalBasisTransform(
    const MR::Vector3f& directionMapToY, const MR::Vector3f& directionMapToZ, const MR::Vector3f& basisOrigin );

/// The global dental axes as the crowns of one jaw give them. Both jaws answer in the same basis, so which
/// jaw a case is read from does not matter; what differs is only which one is there to be read.
struct GlobalDentalOrientation
{
    MR::Vector3f occlusialDirection;
    MR::Vector3f facialDirection;
    MR::Vector3f center;
};

/// Empty when @p teethCenters holds fewer than three crowns, or no symmetrical pair among them.
DATAMODEL_API std::optional<GlobalDentalOrientation> findGlobalDentalOrientation(
    const DentalContainer<MR::Vector3f>& teethCenters, const JawType jawType );

/// getBasisToGlobalFacialOcclusalBasisTransform for directions not yet orthonormal: occlusal is kept, facial is made
/// perpendicular to it. Error when the two are too close to parallel to make a basis.
DATAMODEL_API MR::Expected<MR::AffineXf3f> computeAffineTransformToDefaultFacialOcclusalAxis(
    const MR::Vector3f& currentFacialDirection, const MR::Vector3f& currentOcclusalDirection,
    const MR::Vector3f& center );

/// Bakes that transform into every mesh of pair and returns it. Error when directions make no basis: nothing is
/// transformed then, and pair keeps saying it has no global axes yet.
DATAMODEL_API MR::Expected<MR::AffineXf3f> transformJawPairToDefaultFacialOcclusalAxis(
    const std::shared_ptr<JawPair>& jawPair, const MR::Vector3f& currentFacialDirection,
    const MR::Vector3f& currentOcclusalDirection, const MR::Vector3f& center );

// true if at least one presented tooth of the jaw is moved from its initial position to its final one
DATAMODEL_API bool hasTeethMovement(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );

DATAMODEL_API void initStageController(
    const std::shared_ptr<JawPair>& jawPair, const bool saveSelectedStage = false, const bool sendSignal = true );

DATAMODEL_API const std::string& getRevisionNamePrefix();

DATAMODEL_API DentalBitset getChangedPresentedStatusTeethIds(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const EventDataTeethStatusChanged& eventData );
DATAMODEL_API DentalBitset getChangedPresentedStatusTeethIds(
    const std::shared_ptr<JawPair>& jawPair, const int stageIndex, const EventDataStageChanged& eventData,
    const ExactToothType toothType = ExactToothType::Tooth );

DATAMODEL_API DentalBitset
getPonticsIds( const std::shared_ptr<JawPair>& jawPair, int stageIndex, const JawType jawType = JawType::Unknown );

DATAMODEL_API bool isBuccalAttachment( const Attachment& attachment );
DATAMODEL_API Attachment::ConnectionType attachmentConnectionType( const Attachment& attachment );

// selections over a range of stages
// fromStage toStage
// -1 -1 -> all stages
// n -1 -> stage n
// n m -> stages from n to m
DATAMODEL_API std::unordered_map<StageAndJaw, std::shared_ptr<Aligner>> getAlignersMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStage = -1,
    const int toStage = -1 );
// fromStage toStage
// -1 -1 -> all stages
// n -1 -> stage n
// n m -> stages from n to m
DATAMODEL_API std::unordered_map<StageAndJaw, std::shared_ptr<Fillers>> getFillersMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStage = -1,
    const int toStage = -1 );
// fromStage toStage
// -1 -1 -> all stages
// n -1 -> stage n
// n m -> stages from n to m
DATAMODEL_API std::unordered_map<StageAndJaw, std::shared_ptr<PrintableMatrix>> getPrintableMatricesMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStage = -1,
    const int toStage = -1 );
// fromStage toStage
// -1 -1 -> all stages
// n -1 -> stage n
// n m -> stages from n to m
DATAMODEL_API std::unordered_map<StageAndJaw, std::shared_ptr<PrintableModel>> getPrintableModelsMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStage = -1,
    const int toStage = -1 );
// fromStage/toStage: -1/-1 all stages, n/-1 stage n, n/m range
DATAMODEL_API std::unordered_map<StageAndJaw, std::shared_ptr<StageGingiva>> getStageGingivaMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStage = -1,
    const int toStage = -1 );
// fromStage toStage
// -1 -1 -> all stages
// n -1 -> stage n
// n m -> stages from n to m
DATAMODEL_API std::unordered_map<StageAndJaw, std::shared_ptr<Stage>> getStageMap(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStage = -1,
    const int toStage = -1 );
// fromStage toStage
// -1 -1 -> all stages
// n -1 -> stage n
// n m -> stages from n to m
DATAMODEL_API std::vector<StageAndJaw> listStagesAndJaws(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown, const int fromStage = -1,
    const int toStage = -1 );

// a StageGingiva per stage/jaw of source, of the model target's jaw shows, put on target, its copy; returns how many.
// isRealTime=true reproduces the lightweight on-screen preview instead of full export post-processing
DATAMODEL_API int bakeStageGingivas(
    const std::shared_ptr<JawPair>& source, const std::shared_ptr<JawPair>& target, const bool isRealTime = false );

// The regions carried from oldMesh over to newMesh by the proximity of the faces, as the model does when its mesh
// is replaced; additionalAssociationDistance widens the configured search distance.
DATAMODEL_API PrintableModelRegions remapPrintableModelRegions(
    PrintableModelRegions regions, const MR::Mesh& oldMesh, const MR::Mesh& newMesh, const PrintableModelType type,
    const float additionalAssociationDistance = 0.0f );

// The trimline points moved onto the closest points of mesh, for a mesh whose surface moved.
DATAMODEL_API std::vector<MR::Vector3f> projectTrimlinePoints( std::vector<MR::Vector3f> points, const MR::Mesh& mesh );

} // namespace DataModel
