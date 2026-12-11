#include "JawPair.h"

#include "Case.h"
#include "DataModelUtils.h"
#include "GlobalCoordinateSystem.h"

#include "Geometry/XfUtils.h"

#include "Settings/global_config.h"
#include "Utils/JsonReflections.h"
#include "Utils/Logs.h"
#include "Utils/RandomUtils.h"

#include "MRMesh/MRObjectFactory.h"

namespace
{

// Mode of jump whose key is left out, as open format allows; initial entry marks per-stage map.
// Final alone fits FinalStep and AfterFinal alike: config default decides between them
std::optional<DataModel::VirtualBiteMode> sVirtualBiteModeFromData(
    const std::map<int, MR::AffineXf3f>& stages, const std::optional<MR::AffineXf3f>& final )
{
    using DataModel::VirtualBiteMode;
    if ( stages.contains( 0 ) )
        return final ? VirtualBiteMode::PerStage : VirtualBiteMode::PerStageWithoutFinal;
    if ( !final )
        return {};
    const auto defaultMode = MLHelpers::getConfig<VirtualBiteMode, "technical.VirtualBiteJump.defaultMode">();
    return defaultMode == VirtualBiteMode::AfterFinal ? VirtualBiteMode::AfterFinal : VirtualBiteMode::FinalStep;
}

} // namespace

namespace DataModel
{

MR_ADD_CLASS_FACTORY( JawPair )

JawPair::JawPair()
{
    name_ = "JawPair";
    setLocked( true );
}

std::shared_ptr<MR::Object> JawPair::clone() const
{
    auto res = std::make_shared<JawPair>( ProtectedStruct{}, *this );
    return res;
};

void JawPair::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<JawPair>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void JawPair::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );

    root["GlobalFacialDirection"] = MLHelpers::JsonReflection::serializeObject( globalFacialDirection_ );
    root["GlobalOcclusalDirection"] = MLHelpers::JsonReflection::serializeObject( globalOcclusalDirection_ );
    root["ToothChart"] = MLHelpers::JsonReflection::serializeObject( toothChart_ );
    root["IPRData"] = MLHelpers::JsonReflection::serializeObject( iprData_ );
    root["TreatmentPlanStrategy"] = treatmentPlanStrategy_;
    root["StageRestrictions"] = MLHelpers::JsonReflection::serializeObject( stageRestrictions_ );
    root["CaseType"] = MLHelpers::JsonReflection::serializeObject( getCaseType() );
    root["Product"] = MLHelpers::JsonReflection::serializeObject( product() );
    root["CBCTDataFolder"] = MLHelpers::JsonReflection::serializeObject( pathToCBCTData_ );
    root["CBCTDataName"] = MLHelpers::JsonReflection::serializeObject( nameCBCTDataOnServer_ );
    // Map gets copy of final under its stage for builds that know map only; final-only modes hold just that copy, maybe
    // under stale key, so it is rebuilt. Final is written always, null too: its presence marks this format
    auto virtualBite = virtualBite_.contains( 0 ) ? virtualBite_ : std::map<int, MR::AffineXf3f>{};
    if ( virtualBiteFinal_ )
    {
        // Stage 0 would put map in effect, see getJawVirtualBiteXf
        const auto self = std::dynamic_pointer_cast<JawPair>( getSharedPtr() );
        if ( const int finalStage = self ? getTeethFinalStageIndex( self, JawType::Unknown ) : 0; finalStage > 0 )
            virtualBite[finalStage] = *virtualBiteFinal_;
    }
    root["VirtualBite"] = MLHelpers::JsonReflection::serializeObject( virtualBite );
    root["VirtualBiteNumStages"] = virtualBiteNumStages_;
    root["VirtualBiteFinal"] = MLHelpers::JsonReflection::serializeObject( virtualBiteFinal_ );
    if ( virtualBiteMode_ )
        root["VirtualBiteMode"] = MLHelpers::JsonReflection::serializeObject( *virtualBiteMode_ );
    root["VirtualBiteEnabled"] = MLHelpers::JsonReflection::serializeObject( useVirtualBite_ );
    root["ScallopedTrimlineParams"] = MLHelpers::JsonReflection::serializeObject( scallopedTrimlineParams_ );
    root["TrimlineUserPointsType"] = MLHelpers::JsonReflection::serializeObject( trimlineUserPointsType_ );
    root["Uid"] = uid_;
    root["JawPairParentUid"] = jawPairParentUid_;
    root["RevisionName"] = revisionName_;
    root["RevisionStatus"] = MLHelpers::JsonReflection::serializeObject( revisionStatus_ );
    root["CreatedTime"] = timeCreation_;
    root["UpdatedTime"] = timeUpdated_;
    root["UploadedAt"] = timeUploaded_;

    if ( overBiteJetAnalysis_ )
        root["OverBiteJetAnalysis"] = MLHelpers::JsonReflection::serializeObject( overBiteJetAnalysis_ );

    if ( SerializationGuard::getSerializationType() == CaseFileType::PreviewDoctor ||
         SerializationGuard::getSerializationType() == CaseFileType::PreviewPatient )
    {
        root["RevisionLocked"] = true;
        root["RevisionCanBeUnlocked"] = false;
    }
    else
    {
        root["RevisionLocked"] = isRevisionLocked_;
        root["RevisionCanBeUnlocked"] = isRevisionCanBeUnlocked_;
    }
}

void JawPair::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );

    // required parameters
    MLHelpers::JsonReflection::deserializeObject( globalFacialDirection_, root["GlobalFacialDirection"] );
    MLHelpers::JsonReflection::deserializeObject( globalOcclusalDirection_, root["GlobalOcclusalDirection"] );
    revisionName_ = root["RevisionName"].asString();

    // optional parameters
    if ( root.isMember( "ToothChart" ) )
        MLHelpers::JsonReflection::deserializeObject( toothChart_, root["ToothChart"] );

    if ( root.isMember( "IPRData" ) )
        MLHelpers::JsonReflection::deserializeObject( iprData_, root["IPRData"] );

    if ( root.isMember( "TreatmentPlanStrategy" ) )
        treatmentPlanStrategy_ = root["TreatmentPlanStrategy"].asString();

    if ( root.isMember( "StageRestrictions" ) )
        MLHelpers::JsonReflection::deserializeObject( stageRestrictions_, root["StageRestrictions"] );

    if ( root.isMember( "OverBiteJetAnalysis" ) )
        MLHelpers::JsonReflection::deserializeObject( overBiteJetAnalysis_, root["OverBiteJetAnalysis"] );

    if ( root.isMember( "CaseType" ) )
        MLHelpers::JsonReflection::deserializeObject( caseType_, root["CaseType"] );

    if ( root.isMember( "Product" ) )
        MLHelpers::JsonReflection::deserializeObject( product_, root["Product"] );

    if ( root.isMember( "CBCTDataFolder" ) )
        MLHelpers::JsonReflection::deserializeObject( pathToCBCTData_, root["CBCTDataFolder"] );

    if ( root.isMember( "CBCTDataName" ) )
        MLHelpers::JsonReflection::deserializeObject( nameCBCTDataOnServer_, root["CBCTDataName"] );

    if ( root.isMember( "VirtualBite" ) )
        MLHelpers::JsonReflection::deserializeObject( virtualBite_, root["VirtualBite"] );

    // Older cases knew per-stage jump only, computed up to final, which was last stage then
    if ( root.isMember( "VirtualBiteNumStages" ) )
        virtualBiteNumStages_ = root["VirtualBiteNumStages"].asInt();
    else if ( !virtualBite_.empty() )
        virtualBiteNumStages_ = virtualBite_.rbegin()->first + 1;

    if ( root.isMember( "VirtualBiteFinal" ) )
        MLHelpers::JsonReflection::deserializeObject( virtualBiteFinal_, root["VirtualBiteFinal"] );
    else if ( !virtualBite_.empty() )
        virtualBiteFinal_ = virtualBite_.rbegin()->second;

    if ( root.isMember( "VirtualBiteMode" ) )
        MLHelpers::JsonReflection::deserializeObject( virtualBiteMode_, root["VirtualBiteMode"] );
    else
        virtualBiteMode_ = sVirtualBiteModeFromData( virtualBite_, virtualBiteFinal_ );

    // "VirtualBiteMovingJaw" is neither written nor read: the moving jaw comes from the config,
    // see getVirtualBiteMovingJaw().

    if ( root.isMember( "VirtualBiteEnabled" ) )
        MLHelpers::JsonReflection::deserializeObject( useVirtualBite_, root["VirtualBiteEnabled"] );

    if ( root.isMember( "ScallopedTrimlineParams" ) )
    {
        // a case saved before may lack the members added since, "CrowdingCases" among them
        if ( DeserializationGuard::getDataModelVersion() >= StrictReflectionDataModelVersion )
            MLHelpers::JsonReflection::deserializeObject( scallopedTrimlineParams_, root["ScallopedTrimlineParams"] );
        else
            MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowMissingItems>(
                scallopedTrimlineParams_, root["ScallopedTrimlineParams"] );
    }

    if ( root.isMember( "TrimlineUserPointsType" ) )
        MLHelpers::JsonReflection::deserializeObject( trimlineUserPointsType_, root["TrimlineUserPointsType"] );

    if ( root.isMember( "Uid" ) )
        uid_ = root["Uid"].asString();

    if ( root.isMember( "JawPairParentUid" ) )
        jawPairParentUid_ = root["JawPairParentUid"].asString();

    if ( root.isMember( "RevisionStatus" ) )
        MLHelpers::JsonReflection::deserializeObject( revisionStatus_, root["RevisionStatus"] );

    if ( root.isMember( "CreatedTime" ) )
        timeCreation_ = root["CreatedTime"].asString();

    if ( root.isMember( "UpdatedTime" ) )
        timeUpdated_ = root["UpdatedTime"].asString();

    if ( root.isMember( "UploadedAt" ) )
        timeUploaded_ = root["UploadedAt"].asString();

    if ( root.isMember( "RevisionLocked" ) )
        isRevisionLocked_ = root["RevisionLocked"].asBool();

    if ( root.isMember( "RevisionCanBeUnlocked" ) )
        isRevisionCanBeUnlocked_ = root["RevisionCanBeUnlocked"].asBool();

    // correct parameters if needed

    //  When opening a case with base axes different from those required by the config, we use XF transformation to
    //  rotate the entire JP to the desired position.Thereby providing such a location of the case in world space as
    //  required by the config. The case (JP), as well as all the meshes inside, will then be oriented along the axes
    //  that are registered in JP (i.e., set at the time of its creation), however, taking into account the rotation in
    //  the program, it will be displayed in those coordinates that are registered now(at the time of opening) in the
    //  config.
    if ( globalFacialDirection_ && globalOcclusalDirection_ &&
         ( globalFacialDirection_.value() != DataModel::getGlobalFacialDirection() ||
           globalOcclusalDirection_.value() != DataModel::getGlobalOcclusalDirection() ) )
    {
        // create transform from world basis to library basis
        const MR::AffineXf3f worldToJawPairBasis =
            XfUtils::worldToBasis( globalFacialDirection_.value(), globalOcclusalDirection_.value(), {} );
        // transform from world basis to global facial/occlusal basis
        const MR::AffineXf3f worldToGlobalFacialOcclusalBasis = getWorldBasisToGlobalFacialOcclusalBasisTransform();
        DentalObject::setXf( worldToGlobalFacialOcclusalBasis * worldToJawPairBasis.inverse() );
    }

    if ( name_.empty() )
        name_ = "JawPair";

    if ( uid_.empty() )
        initUid();

    if ( caseType_ == Utils::CaseType::Invalid )
        setCaseType( Utils::CaseType::Orthodontical );

    if ( treatmentPlanStrategy_.empty() )
    {
        treatmentPlanStrategy_ = DataModel::readDefaultStageRestrictionsPreset();
        Logs::info( "Jaw pair json has no TPSType, setted to default; tpsType: {} ", treatmentPlanStrategy_ );
    }

    const std::string treatmentRestrictionsProfile = "Normal";
    if ( const auto restrictions = DataModel::readTreatmentRestrictions( treatmentRestrictionsProfile ) )
    {
        treatmentRestrictions_ = *restrictions;
        Logs::info( "Read treatment restrictions; profile: {} ", treatmentRestrictionsProfile );
    }

    if ( stageRestrictions_.empty() )
    {
        if ( const auto restrictions = DataModel::readStageRestrictions( treatmentPlanStrategy_ ) )
        {
            stageRestrictions_ = *restrictions;
            Logs::info(
                "Jaw pair json has no StageRestrictions, setted to default; tpsType: {} ", treatmentPlanStrategy_ );
        }
    }
}

void JawPair::setVirtualBite( VirtualBiteXfs bite )
{
    virtualBite_ = std::move( bite.stages );
    virtualBiteNumStages_ = bite.numStages;
    virtualBiteFinal_ = bite.final;
    virtualBiteMode_ = bite.mode;
}

void JawPair::clearVirtualBite()
{
    virtualBite_.clear();
    virtualBiteNumStages_ = 0;
    virtualBiteFinal_.reset();
    virtualBiteMode_.reset();
}

void JawPair::resetVirtualBiteStages()
{
    if ( !virtualBite_.empty() )
        virtualBite_ = { { 0, MR::AffineXf3f() } };
    // Fits no stages count, so intermediate stages read as stale
    virtualBiteNumStages_ = 0;
}

JawType JawPair::getVirtualBiteMovingJaw() const
{
    // Not value_or: the config must not be read when the override is set, the getter is on a hot path
    // (getJawTransform is called per jaw per stage).
    return virtualBiteMovingJaw_ ? *virtualBiteMovingJaw_
                                 : MLHelpers::getConfig<JawType, "technical.VirtualBiteJump.movingJaw">();
}

void JawPair::setGlobalFacialOcclusalDirections(
    const MR::Vector3f& globalFacialDirection, const MR::Vector3f& globalOcclusalDirection )
{
    globalFacialDirection_ = globalFacialDirection;
    globalOcclusalDirection_ = globalOcclusalDirection;
}

void JawPair::clearGlobalFacialOcclusalAxes()
{
    globalFacialDirection_ = {};
    globalOcclusalDirection_ = {};
    DentalObject::setXf( {} );
}

void JawPair::setCaseType( const Utils::CaseType caseType )
{
    caseType_ = caseType;
    Logs::info( "Set case type : {} ", MLHelpers::JsonReflection::serializeObject( caseType_ ).toStyledString() );
}

void JawPair::initUid()
{
    uid_ = Utils::Random::generateUuidStr();
}

} // namespace DataModel
