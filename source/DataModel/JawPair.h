#pragma once

#include "exports.h"

#include "CBCTSource.h"
#include "DentalContainer.h"
#include "DentalObject.h"
#include "JawType.h"
#include "Product.h"
#include "ScallopedTrimlineParams.h"
#include "SupplymentaryData.h"
#include "TeethIPR.h"
#include "ToothChart.h"
#include "ToothPairId.h"
#include "TreatmentPlanStrategy.h"

#include "Utils/CaseType.h"

enum class TRIMLINE_USER_POINTS_TYPE
{
    BASIC, // 1 pt at each tooth side
    SCALLOPED, // 3 pts at each tooth side, placing those points into black triangles
    SCALLOPED_BY_DIRS, // 3 pts at each tooth side, computing those points by directions to prev/next teeth
                       // by filtering tooth area boundary verts
    SCALLOPED_BY_TEETH, // 3 pts at each tooth side, computing those points by directions to prev/next teeth
                        // by crossing tooth area boundary with rays
    SCALLOPED_BY_MARKED_PRINTABLE_MODEL, // 3 pts at each tooth side, using bitsets on a printed model
                                         // filtering away boundary with filler and neighbor teeth
    SCALLOPED_PARAMETRISED // Defined by set of parameters for each tooth
};

// An util to get a type of a scalloped trimline used (for JawPair and for ExportLazyPlugin)
// TODO: maybe move it to config
constexpr TRIMLINE_USER_POINTS_TYPE getScallopedTrimlineType()
{
    return TRIMLINE_USER_POINTS_TYPE::SCALLOPED_PARAMETRISED;
}

namespace DataModel
{

enum class RevisionStatus
{
    None,
    Approved,
    Rejected,
};

// How bite jump is distributed over stages; stored with jump, read from its data when key is left out
enum class VirtualBiteMode
{
    PerStage, // every stage but initial
    PerStageWithoutFinal, // every stage but initial and final
    FinalStep, // only final stage, shown on it
    AfterFinal, // only final stage, shown as extra step after it
};

// Whether bite jump is shown when case is opened
enum class VirtualBiteOnCaseOpen
{
    Saved, // as it was saved
    ShowIfComputed,
    Hide,
};

struct VirtualBiteXfs
{
    std::map<int, MR::AffineXf3f> stages; // per-stage modes only, initial gets identity
    int numStages = 0; // stages count stages map is computed for
    std::optional<MR::AffineXf3f> final;
    std::optional<VirtualBiteMode> mode; // set with computed jump
};

#ifndef VIEWER_ONLY
class SkullVoxels;
#endif

class JawPair : public DentalObject
{
public:
    DATAMODEL_API JawPair();
    JawPair( JawPair&& ) noexcept = default;
    JawPair& operator=( JawPair&& ) noexcept = default;
    virtual ~JawPair() = default;

    constexpr static const char* TypeName() noexcept { return "JawPair"; }
    virtual const char* typeName() const override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    JawPair( ProtectedStruct, const JawPair& obj ) : JawPair( obj ) {}

    virtual std::shared_ptr<MR::Object> clone() const override;
    virtual void setXf( const MR::AffineXf3f&, MR::ViewportId = {} ) override final
    {
        MLHelpers::fatalError( "Function setXf() is not allowed" );
    }
    virtual void resetXf( MR::ViewportId ) override final
    {
        MLHelpers::fatalError( "Function resetXf() is not allowed" );
    }

    // Returns the O/F directions at the time of case creation.
    // May different from the output of the
    // DataModel::getGlobalFacialDirection()/DataModel::getGlobalOcclusalDirection() functions if the desired O/F
    // directions were changed in the config from the time the case was created to the time it was opened. If different,
    // the JP as a whole will have a non-trivial XF
    const std::optional<MR::Vector3f>& getGlobalFacialDirection() const { return globalFacialDirection_; }
    const std::optional<MR::Vector3f>& getGlobalOcclusalDirection() const { return globalOcclusalDirection_; }

    DATAMODEL_API void setGlobalFacialOcclusalDirections(
        const MR::Vector3f& globalFacialDirection, const MR::Vector3f& globalOcclusalDirection );
    DATAMODEL_API void resetGlobalFacialOcclusalDirections()
    {
        globalFacialDirection_ = {};
        globalOcclusalDirection_ = {};
    }

    /// Clears stored global facial/occlusal directions and the jaw-pair basis transform (state before first
    /// Occlusal/Facial apply).
    DATAMODEL_API void clearGlobalFacialOcclusalAxes();

    DATAMODEL_API Product& product() { return product_; }
    DATAMODEL_API const Product& product() const { return product_; }

    const ToothChart& getToothChart() const { return toothChart_; }
    ToothChart& getToothChartRef() { return toothChart_; }
    void setToothChart( ToothChart toothChart ) { toothChart_ = std::move( toothChart ); }

    void setTrimlineUserPointsType( const TRIMLINE_USER_POINTS_TYPE trimlineUserPointsType )
    {
        trimlineUserPointsType_ = trimlineUserPointsType;
    }
    TRIMLINE_USER_POINTS_TYPE getTrimlineUserPointsType() const { return trimlineUserPointsType_; }

    DATAMODEL_API void setScallopedTrimlineParams( ScallopedTrimlineParams scallopedTrimlineParams )
    {
        scallopedTrimlineParams_ = scallopedTrimlineParams;
    }
    DATAMODEL_API ScallopedTrimlineParams getScallopedTrimlineParams() { return scallopedTrimlineParams_; }

    const std::map<ToothPairId, std::map<int, float>>& getIPR() const { return iprData_; }
    std::map<ToothPairId, std::map<int, float>>& getIPRref() { return iprData_; }
    void setIPR( std::map<ToothPairId, std::map<int, float>> ipr ) { iprData_ = ipr; }

    void setTreatmentPlanStrategy( const std::string& type ) { treatmentPlanStrategy_ = type; }
    const std::string& getTreatmentPlanStrategy() const { return treatmentPlanStrategy_; }

    void setStageRestrictions( const DentalContainer<ClinicalRestriction>& stageRestrictions )
    {
        stageRestrictions_ = stageRestrictions;
    }
    void setTreatmentRestrictions( const DentalContainer<ClinicalRestriction>& treatmentRestrictions )
    {
        treatmentRestrictions_ = treatmentRestrictions;
    }
    DATAMODEL_API const std::optional<OverbiteOverjetAnalysis>& getOverbiteOverjetAnalysis() const
    {
        return overBiteJetAnalysis_;
    }
    DATAMODEL_API void setOverbiteOverjetAnalysis( const OverbiteOverjetAnalysis& analysis )
    {
        overBiteJetAnalysis_ = analysis;
    }
    DATAMODEL_API const DentalContainer<ClinicalRestriction>& getStageRestrictions() const
    {
        return stageRestrictions_;
    }
    DATAMODEL_API const DentalContainer<ClinicalRestriction>& getTreatmentRestrictions() const
    {
        return treatmentRestrictions_;
    }
    // Only the flag: in the scene a revision is locked by DataModel::lockRevision, which tells its editors
    DATAMODEL_API void lockRevision( bool lock ) { isRevisionLocked_ = lock; }
    DATAMODEL_API bool isRevisionLocked() const { return isRevisionLocked_; }
    DATAMODEL_API bool isRevisionCanBeUnlocked() const { return isRevisionCanBeUnlocked_; }
    DATAMODEL_API void setRevisionCanBeUnlocked( const bool isRevisionCanBeUnlocked )
    {
        isRevisionCanBeUnlocked_ = isRevisionCanBeUnlocked;
    }

    DATAMODEL_API const Utils::CaseType getCaseType() const { return caseType_; }
    DATAMODEL_API void setCaseType( const Utils::CaseType caseType );

    DATAMODEL_API const std::filesystem::path& getPathToCBCTData() const { return pathToCBCTData_; }
    DATAMODEL_API void setPathToCBCTData( const std::filesystem::path& pathToCBCTData )
    {
        pathToCBCTData_ = pathToCBCTData;
    }
    DATAMODEL_API const std::filesystem::path& getCBCTDataNameOnServer() const { return nameCBCTDataOnServer_; }
    CBCTSource getCBCTSource() const { return { pathToCBCTData_, nameCBCTDataOnServer_ }; }
    DATAMODEL_API void setCBCTDataNameOnServer( const std::filesystem::path& nameCBCTDataFile )
    {
        nameCBCTDataOnServer_ = nameCBCTDataFile;
    }

    void initUid();
    DATAMODEL_API const std::string& getUid() const { return uid_; }
    DATAMODEL_API const std::string& getParentJawPairUid() const { return jawPairParentUid_; }
    DATAMODEL_API void setParentJawPairUid( const std::string& uid ) { jawPairParentUid_ = uid; }

    DATAMODEL_API void setRevisionName( const std::string& revisionName ) { revisionName_ = revisionName; }
    DATAMODEL_API const std::string& getRevisionName() const { return revisionName_; }
    DATAMODEL_API void setTimeCreated( const std::string& timeCreation ) { timeCreation_ = timeCreation; }
    DATAMODEL_API const std::string& getTimeCreated() const { return timeCreation_; }
    DATAMODEL_API void setTimeUpdated( const std::string& timeUpdated ) { timeUpdated_ = timeUpdated; }
    DATAMODEL_API const std::string& getTimeUpdated() const { return timeUpdated_; }
    DATAMODEL_API void setTimeUploaded( const std::string& timeUploaded ) { timeUploaded_ = timeUploaded; }
    DATAMODEL_API const std::string& getTimeUploaded() const { return timeUploaded_; }

    DATAMODEL_API void setRevisionStatus( const RevisionStatus revisionStatus ) { revisionStatus_ = revisionStatus; }
    DATAMODEL_API RevisionStatus getRevisionStatus() const { return revisionStatus_; }

    DATAMODEL_API void setVirtualBite( VirtualBiteXfs bite );
    DATAMODEL_API void clearVirtualBite();
    // Drops per-stage jumps but initial identity, which keeps mode; final stays, as staging does not change it
    DATAMODEL_API void resetVirtualBiteStages();
    DATAMODEL_API void setVirtualBiteFinal( const MR::AffineXf3f& xf ) { virtualBiteFinal_ = xf; }
    DATAMODEL_API void setVirtualBiteStage( const int stage, const MR::AffineXf3f& xf ) { virtualBite_[stage] = xf; }
    DATAMODEL_API const std::map<int, MR::AffineXf3f>& getVirtualBite() const { return virtualBite_; }
    DATAMODEL_API const std::optional<MR::AffineXf3f>& getVirtualBiteFinal() const { return virtualBiteFinal_; }
    DATAMODEL_API int getVirtualBiteNumStages() const { return virtualBiteNumStages_; }
    // Empty without jump; see getVirtualBiteMode() for mode in effect
    DATAMODEL_API const std::optional<VirtualBiteMode>& getVirtualBiteModeField() const { return virtualBiteMode_; }

    // Session-only override of the moving jaw (the dev-mode switcher); not serialized.
    DATAMODEL_API void setVirtualBiteMovingJaw( JawType jaw ) { virtualBiteMovingJaw_ = jaw; }
    // Returns the override if it was set, otherwise the current config value.
    DATAMODEL_API JawType getVirtualBiteMovingJaw() const;

    bool isVirtualBiteJumpEnabled() const { return useVirtualBite_; }
    void enableVirtualBiteJump( const bool useVirtualBite ) { useVirtualBite_ = useVirtualBite; }
    // Not saved: AfterFinal shows jump only on extra stage after final, see isVirtualBiteApplied()
    bool isOnBiteJumpStage() const { return onBiteJumpStage_; }
    void setOnBiteJumpStage( const bool on ) { onBiteJumpStage_ = on; }

#ifndef VIEWER_ONLY
    DATAMODEL_API void setSkull( const std::shared_ptr<SkullVoxels>& scull ) { scull_ = scull; }
    DATAMODEL_API const std::shared_ptr<SkullVoxels>& getSkull() const { return scull_; }
#endif
protected:
    JawPair( const JawPair& ) = default;

    virtual void swapBase_( MR::Object& other ) override;
    virtual void serializeFields_( Json::Value& root ) const override;
    virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    std::optional<MR::Vector3f> globalOcclusalDirection_;
    std::optional<MR::Vector3f> globalFacialDirection_;
    ToothChart toothChart_;
    std::map<ToothPairId, std::map<int, float>> iprData_; // <toothPairId, <stageNumber, iprValue>>
    std::optional<OverbiteOverjetAnalysis> overBiteJetAnalysis_;
    std::string treatmentPlanStrategy_;
    DentalContainer<ClinicalRestriction> stageRestrictions_;
    DentalContainer<ClinicalRestriction> treatmentRestrictions_;
    bool isRevisionLocked_ = false;
    bool isRevisionCanBeUnlocked_ = true;
    Utils::CaseType caseType_ = Utils::CaseType::Invalid;
    Product product_;
    std::filesystem::path pathToCBCTData_; // local path
    // In ExportPlugin: type of a set of basic (== user-defined) points to biuld trimline
    TRIMLINE_USER_POINTS_TYPE trimlineUserPointsType_ = getScallopedTrimlineType();
    std::filesystem::path nameCBCTDataOnServer_;
    std::string uid_; // unique jaw pair identifier (serializible)
    std::string jawPairParentUid_; // unique parent jaw pair identifier (serializible)
    std::string revisionName_;
    // ISO-8601 in UTC, server's form "2026-10-30T00:00:00.000000Z"; older cases carry local time without zone
    std::string timeCreation_;
    // When the server says the revision was uploaded, as it says it: UTC with the zone dropped and the 'T'
    // turned into a space ("2026-10-30 00:00:00"). Compared with the server's own value and nothing else -
    // it is not a time of anybody's clock, so it is not for a screen
    std::string timeUpdated_;
    // Server's updatedAt exactly as sent ("2026-10-30T00:00:00.000000Z"), kept from the merge on. Read by nobody
    // yet: comparison stays on timeUpdated_ while older builds live (plan item 24)
    std::string timeUploaded_;
    RevisionStatus revisionStatus_ = RevisionStatus::None;

    std::map<int, MR::AffineXf3f> virtualBite_; // Bite Xfs by stage; missing stage has no jump
    int virtualBiteNumStages_ = 0; // stages count map is computed for; map is stale on other count
    std::optional<MR::AffineXf3f> virtualBiteFinal_; // final stage reads it, not map
    std::optional<VirtualBiteMode> virtualBiteMode_;
    std::optional<JawType> virtualBiteMovingJaw_;

    ScallopedTrimlineParams scallopedTrimlineParams_;

    bool useVirtualBite_ = false;
    bool onBiteJumpStage_ = false;

#ifndef VIEWER_ONLY
    std::shared_ptr<SkullVoxels> scull_;
#endif
};

} // namespace DataModel
