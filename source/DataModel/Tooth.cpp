#include "Tooth.h"

#include "Case.h"

#include "Geometry/GeometryDataUpdater.h"
#include "Geometry/XfUtils.h"

#include "Utils/JsonReflections.h"
#include "Utils/Logs.h"

#include "MRMesh/MRMakeRigidXf.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace
{

constexpr char TOOTH_LANDMARKS[] = "ToothLandmarks";
constexpr char TOOTH_LANDMARK_AXES[] = "ToothLandmarkAxes";
constexpr char TOOTH_LANDMARK_POINTS[] = "ToothLandmarkPoints";

} // namespace

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Tooth )

Tooth::Tooth() : DentalMeshObject()
{
    stages_.initStages();
}

Tooth::Tooth( const Tooth& other ) : DentalMeshObject( other )
{
    copyInternalData_( other );
}

void Tooth::copyInternalData_( const Tooth& other )
{
    toothID_ = other.toothID_;
    buccalDirection_ = other.buccalDirection_;
    occlusalDirection_ = other.occlusalDirection_;
    origin_ = other.origin_;
    stages_ = other.stages_;
    matchedToLibraryTooth_ = other.matchedToLibraryTooth_;
    if ( other.crownFaces_ )
        crownFaces_ = *other.crownFaces_;
    mesialDirection_ = other.mesialDirection_;
    stagesSplitFlag_ = other.stagesSplitFlag_;
    landmarksModel_ = other.landmarksModel_;
}

std::shared_ptr<MR::Object> Tooth::clone() const
{
    auto res = std::make_shared<Tooth>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Tooth::shallowClone() const
{
    auto res = std::make_shared<Tooth>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void Tooth::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Tooth>() )
    {
        std::swap( *this, *otherObject );
        keepRuntimeHighlight_( *otherObject );
    }
    else
    {
        assert( false );
    }
};

void Tooth::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );

    root["ToothID"] = MLHelpers::JsonReflection::serializeObject( toothID_ );
    root["ToothOcclusalDirection"] = MLHelpers::JsonReflection::serializeObject( occlusalDirection_ );
    root["ToothBuccalDirection"] = MLHelpers::JsonReflection::serializeObject( buccalDirection_ );
    root["ToothMesialDirection"] = MLHelpers::JsonReflection::serializeObject( mesialDirection_ );
    root["ToothOrigin"] = MLHelpers::JsonReflection::serializeObject( origin_ );
    root["ToothStagesData"] = MLHelpers::JsonReflection::serializeObject( stages_ );
    root["MatchedToLibraryTooth"] = MLHelpers::JsonReflection::serializeObject( matchedToLibraryTooth_ );
    root["Crown"] = MLHelpers::JsonReflection::serializeObject( crownFaces_ );

    serializeLandmarks_( root );
}

void Tooth::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );

    // required parameters
    MLHelpers::JsonReflection::deserializeObject( toothID_, root["ToothID"] );
    MLHelpers::JsonReflection::deserializeObject( occlusalDirection_, root["ToothOcclusalDirection"] );
    MLHelpers::JsonReflection::deserializeObject( buccalDirection_, root["ToothBuccalDirection"] );

    // optional parameters
    if ( root.isMember( "ToothMesialDirection" ) )
        MLHelpers::JsonReflection::deserializeObject( mesialDirection_, root["ToothMesialDirection"] );

    if ( root.isMember( "ToothOrigin" ) )
        MLHelpers::JsonReflection::deserializeObject( origin_, root["ToothOrigin"] );

    if ( root.isMember( "MatchedToLibraryTooth" ) )
        MLHelpers::JsonReflection::deserializeObject( matchedToLibraryTooth_, root["MatchedToLibraryTooth"] );

    if ( root.isMember( "Crown" ) )
        MLHelpers::JsonReflection::deserializeObject( crownFaces_, root["Crown"] );

    if ( DeserializationGuard::getDataModelVersion() >= 4 )
    {
        if ( root.isMember( "ToothStagesData" ) )
            MLHelpers::JsonReflection::deserializeObject( stages_, root["ToothStagesData"] );
    }
    else
    {
        if ( root.isMember( "ToothStagesData" ) )
        {
            try
            { // TODO: Pavel Pestov: fast fix for opening old case during development, remove this try-catch later
              // TODO: S. Kravchenko: and allowMissingItems flag as well

                Json::Value toothStagesValue = root["ToothStagesData"];
                if ( toothStagesValue.isMember( "Stages" ) && !toothStagesValue.isMember( "KeyPoints" ) )
                {
                    // Backward compatibility: "KeyPoints" was named "Stages" in SI v.1.0.10 and before
                    toothStagesValue["KeyPoints"] = toothStagesValue["Stages"];
                    toothStagesValue.removeMember( "Stages" );
                }

                MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowMissingItems>(
                    stages_, toothStagesValue );
            }
            catch ( ... )
            {
                Logs::error( "Failed to read ToothStagesData from case" );
            }
        }
    }
    stages_.validate();

    deserializeLandmarks_( root );
}

GeometryDataUpdater::ValidationResult Tooth::validateDataForSerialize_() const
{
    auto validationResult = DentalMeshObject::validateDataForSerialize_();
    if ( crownFaces_ )
    {
        emplace_back_opt(
            validationResult,
            GeometryDataUpdater::faceBitSetSerializeValidation(
                *crownFaces_, meshPtr()->topology, std::string( MLHelpers::typeName( *this ) ) + "::crownFaces_" ) );
    }
    return validationResult;
}

void Tooth::serializeLandmarks_( Json::Value& root ) const
{
    Json::Value& landmarksRoot = root[TOOTH_LANDMARKS];
    landmarksRoot[TOOTH_LANDMARK_AXES] = MLHelpers::JsonReflection::serializeObject( landmarksModel_.axes() );
    landmarksRoot[TOOTH_LANDMARK_POINTS] = MLHelpers::JsonReflection::serializeObject( landmarksModel_.points() );
}

void Tooth::deserializeLandmarks_( const Json::Value& root )
{
    if ( !root.isMember( TOOTH_LANDMARKS ) )
        return;

    const Json::Value& landmarksRoot = root[TOOTH_LANDMARKS];

    if ( landmarksRoot.isMember( TOOTH_LANDMARK_AXES ) )
    {
        const auto& existingAxes = landmarksModel_.axes();

        std::unordered_map<ToothLandmarkAxis, std::optional<MR::Vector3f>> axes;
        MLHelpers::JsonReflection::deserializeObject( axes, landmarksRoot[TOOTH_LANDMARK_AXES] );
        for ( const auto& [lmAxis, vec] : axes )
        {
            if ( existingAxes.contains( lmAxis ) && vec )
                landmarksModel_.setAxis( lmAxis, *vec );
        }
    }

    if ( landmarksRoot.isMember( TOOTH_LANDMARK_POINTS ) )
    {
        const auto& existingPoints = landmarksModel_.points();

        std::unordered_map<ToothLandmarkPoint, std::optional<MR::Vector3f>> points;
        MLHelpers::JsonReflection::deserializeObject( points, landmarksRoot[TOOTH_LANDMARK_POINTS] );
        for ( const auto& [lmPoint, vec] : points )
        {
            if ( existingPoints.contains( lmPoint ) && vec )
                landmarksModel_.setPoint( lmPoint, *vec );
        }
    }
}

void Tooth::setAnatomicalBasis( const MR::AffineXf3f& basis )
{
    auto orthoNormalBasis = XfUtils::xfOrthoNormalize( basis );
    auto axisMatrix = orthoNormalBasis.A.transposed();
    occlusalDirection_ = axisMatrix.z.normalized();
    buccalDirection_ = axisMatrix.y.normalized();
    updateBuccalDirection_();
    setOrigin( orthoNormalBasis.b );
}

MR::AffineXf3f Tooth::getAnatomicalBasis() const
{
    return getBasis();
}

void Tooth::setOcclusalDirection( const MR::Vector3f& occlusalDirection )
{
    occlusalDirection_ = occlusalDirection.normalized();
    updateBuccalDirection_();
}

void Tooth::setBuccalDirection( const MR::Vector3f& buccalDirection )
{
    buccalDirection_ = buccalDirection.normalized();
    updateBuccalDirection_();
}

const MR::Vector3f& Tooth::getMesialDirection() const
{
    if ( !mesialDirection_ )
    {
        MR::Vector3f x = cross( buccalDirection_, occlusalDirection_ );
        if ( ToothID::needFlipMesialDistal( toothID_ ) )
        {
            x = -x;
        }
        mesialDirection_ = x;
    }
    return *mesialDirection_;
}

const MR::Vector3f& Tooth::getOrigin() const
{
    if ( !origin_ )
    {
        assert( origin_ );
        Logs::warn( "The tooth origin is absent. It must be correctly sourced from the library as intended." );
        assert( data_.mesh );
        origin_ = data_.mesh->getBoundingBox().center();
    }
    return *origin_;
}

void Tooth::setOrigin( const MR::Vector3f& origin )
{
    origin_ = origin;
}

MR::AffineXf3f Tooth::getBasis() const
{
    return XfUtils::worldToBasis( buccalDirection_, occlusalDirection_, getOrigin() );
}

const ToothStages& Tooth::getStages() const
{
    return stages_;
}

ToothStages& Tooth::getStages()
{
    return stages_;
}

void Tooth::setStagesSplitFlag( bool flag )
{
    stagesSplitFlag_ = flag;
}

bool Tooth::getStagesSplitFlag()
{
    return stagesSplitFlag_;
}

void Tooth::updateAnatomicalBasis( MR::AffineXf3f xf )
{
    if ( !XfUtils::isOrthonormal( xf.A ) )
        xf = MR::makeRigidXf( *this->meshPtr(), xf );

    const MR::Vector3f oldOcclusal = getOcclusalDirection();
    const MR::Vector3f oldBuccal = getBuccalDirection();
    // Only normalize non-zero axes: normalized(0) is undefined / NaN in MeshLib.
    if ( oldOcclusal.lengthSq() > 0.f )
        occlusalDirection_ = ( xf.A * oldOcclusal ).normalized();
    else
        occlusalDirection_ = {};
    if ( oldBuccal.lengthSq() > 0.f )
        buccalDirection_ = ( xf.A * oldBuccal ).normalized();
    else
        buccalDirection_ = {};
    updateBuccalDirection_();
    setOrigin( xf( getOrigin() ) );
}

void Tooth::updateBuccalDirection_()
{
    mesialDirection_.reset();
    if ( buccalDirection_ == MR::Vector3f{} || occlusalDirection_ == MR::Vector3f{} )
    {
        return;
    }
    const MR::Vector3f x = cross( buccalDirection_, occlusalDirection_ );
    buccalDirection_ = cross( occlusalDirection_, x ).normalized();
}

std::optional<MR::Vector3f> Tooth::getLandmarkAxis( ToothLandmarkAxis lmAxis ) const
{
    return landmarksModel_.getAxis( lmAxis );
}

void Tooth::setLandmarkAxis( ToothLandmarkAxis lmAxis, const MR::Vector3f& newAxis )
{
    landmarksModel_.setAxis( lmAxis, newAxis );
}

std::optional<MR::Vector3f> Tooth::getLandmarkPoint( ToothLandmarkPoint lmPoint ) const
{
    return landmarksModel_.getPoint( lmPoint );
}

void Tooth::setLandmarkPoint( ToothLandmarkPoint lmPoint, const MR::Vector3f& newPoint )
{
    landmarksModel_.setPoint( lmPoint, newPoint );
}

void Tooth::onGeometryChanged( const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup )
{
    if ( backup )
    {
        if ( const auto data = std::dynamic_pointer_cast<Tooth::DentalData>( backup->dentalData ) )
        {
            // we want to protect from corruption dental data while mesh changing and we restore dental data before
            // geometry changed (this code may be removed later after all the problems with unauthorized data
            // modification are resolved.)
            crownFaces_ = data->crown;

            if ( crownFaces_ && crownFaces_->any() )
            {
                if ( backup->meshBeforeChanges && *backup->meshBeforeChanges != *meshPtr() )
                {
                    GeometryDataUpdater::GeometryUpdaterData geometryUpdaterData{
                        *backup->meshBeforeChanges, *meshPtr() };
                    GeometryDataUpdater::update( geometryUpdaterData, *crownFaces_ );
                }
            }
        }
    }
    DentalMeshObject::onGeometryChanged( backup );
}

std::shared_ptr<DentalMeshObject::DentalData> Tooth::cloneDentalData() const
{
    const auto data = std::make_shared<Tooth::DentalData>( std::move( *DentalMeshObject::cloneDentalData() ) );
    data->crown = crownFaces_;
    return data;
}

void Tooth::swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData )
{
    DentalMeshObject::swapDentalData( dentalData );
    if ( auto dentalToothData = std::dynamic_pointer_cast<Tooth::DentalData>( dentalData ) )
    {
        std::swap( crownFaces_, dentalToothData->crown );
    }
}

bool Tooth::isNeedCloneDentalDataBeforeGeometryChanged_()
{
    if ( DentalMeshObject::isNeedCloneDentalDataBeforeGeometryChanged_() )
        return true;

    if ( crownFaces_ && crownFaces_->any() )
        return true;

    return false;
}

} // namespace DataModel
