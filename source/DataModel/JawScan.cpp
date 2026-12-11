#include "JawScan.h"

#include "Geometry/GeometryDataUpdater.h"

#include "Utils/ContainerUtils.h"
#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{
const int cCurrentTrimLineVersion = 0;

MR_ADD_CLASS_FACTORY( JawScan )

std::shared_ptr<MR::Object> JawScan::clone() const
{
    auto res = std::make_shared<JawScan>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> JawScan::shallowClone() const
{
    auto res = std::make_shared<JawScan>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void JawScan::addTeethAreaPoints(
    const std::vector<MR::MeshTriPoint>& points, const ToothID tid, const bool isOrderedContour )
{
    std::vector<MR::Vector3f> pointsArea;
    pointsArea.reserve( points.size() );
    for ( const auto& point : points )
    {
        pointsArea.push_back( meshPtr()->orgPnt( point.e ) );
    }

    teethAreaPoints_.push_back( { pointsArea, tid } );
    teethAreaIsOrderedContours_.push_back( isOrderedContour );
}

void JawScan::clearTeethAreaPoints()
{
    teethAreaPoints_.clear();
    teethAreaIsOrderedContours_.clear();
}

void JawScan::applyXfToTeethAreaPoints( const MR::AffineXf3f& xf )
{
    for ( auto& toothPoints : teethAreaPoints_ )
    {
        for ( auto& point : toothPoints.first )
        {
            point = xf( point );
        }
    }
}

std::vector<std::pair<std::vector<MR::MeshTriPoint>, ToothID>> JawScan::getTeethAreaPoints() const
{
    std::vector<std::pair<std::vector<MR::MeshTriPoint>, ToothID>> points;
    points.reserve( teethAreaPoints_.size() );
    for ( auto& toothArea : teethAreaPoints_ )
    {
        std::vector<MR::MeshTriPoint> area;
        area.reserve( toothArea.first.size() );
        for ( auto point : toothArea.first )
        {
            auto res = meshPtr()->projectPoint( point, 0.1f, nullptr );
            if ( res )
            {
                area.push_back( res.mtp( meshPtr()->topology ) );
            }
        }

        points.push_back( { area, toothArea.second } );
    }

    return points;
}

std::vector<bool> JawScan::getTeethAreaIsOrderedContours() const
{
    return teethAreaIsOrderedContours_;
}

void JawScan::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<JawScan>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void JawScan::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );

    root["JawType"] = MLHelpers::JsonReflection::serializeObject( type_ );
    if ( !teethAreaPoints_.empty() )
    {
        const auto [points, ids] = Utils::Container::splitVectorPairs( teethAreaPoints_ );
        DentalContainer<size_t> idsMap;
        for ( size_t i = 0; i < ids.size(); ++i )
        {
            if ( ids[i].isValid() )
            {
                idsMap[ids[i]] = i;
            }
        }
        root["TeethAreaPoints"] = MLHelpers::JsonReflection::serializeObject( points );
        root["TeethAreaIds"] = MLHelpers::JsonReflection::serializeObject( idsMap );
        if ( !teethAreaIsOrderedContours_.empty() )
        {
            root["TeethAreaOrderedContours"] =
                MLHelpers::JsonReflection::serializeObject( teethAreaIsOrderedContours_ );
        }
    }

    if ( !teethArea_.empty() )
    {
        root["TeethArea"] = MLHelpers::JsonReflection::serializeObject( teethArea_ );
    }

    if ( !trimline_.empty() )
    {
        std::vector<MR::Vector3f> toSave;
        for ( auto& element : trimline_ )
            toSave.push_back( data_.mesh->triPoint( element ) );

        root["TrimLineForVeneer"]["Version"] = cCurrentTrimLineVersion;
        root["TrimLineForVeneer"]["Points"] = MLHelpers::JsonReflection::serializeObject( toSave );
    }
}

void JawScan::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );

    MLHelpers::JsonReflection::deserializeObject( type_, root["JawType"] );

    if ( root["TeethAreaPoints"] )
    {
        std::vector<std::vector<MR::Vector3f>> points;
        MLHelpers::JsonReflection::deserializeObject( points, root["TeethAreaPoints"] );
        std::vector<ToothID> ids( points.size(), ToothID() );
        if ( root["TeethAreaIds"] )
        {
            DentalContainer<size_t> idsMap;
            MLHelpers::JsonReflection::deserializeObject( idsMap, root["TeethAreaIds"] );
            for ( auto it : idsMap )
            {
                ids[*it] = it.id();
            }
        }
        teethAreaPoints_ = Utils::Container::combineVectorPairs( points, ids );
    }

    if ( root["TeethAreaOrderedContours"] )
    {
        MLHelpers::JsonReflection::deserializeObject( teethAreaIsOrderedContours_, root["TeethAreaOrderedContours"] );
    }

    if ( root["TeethArea"] )
    {
        MLHelpers::JsonReflection::deserializeObject( teethArea_, root["TeethArea"] );
    }

    if ( root["TrimLineForVeneer"] && root["TrimLineForVeneer"].isObject() )
    {
        if ( root["TrimLineForVeneer"]["Version"] && !root["TrimLineForVeneer"]["Version"].isNull() &&
             root["TrimLineForVeneer"]["Version"].isInt() )
        {
            int version = root["TrimLineForVeneer"]["Version"].asInt();
            if ( version == cCurrentTrimLineVersion )
            {
                assert( data_.mesh );
                if ( data_.mesh )
                {
                    trimline_.clear();
                    std::vector<MR::Vector3f> forLoad;
                    MLHelpers::JsonReflection::deserializeObject( forLoad, root["TrimLineForVeneer"]["Points"] );
                    if ( forLoad.size() )
                    {
                        for ( auto& element : forLoad )
                        {
                            if ( auto meshProjectionResult = data_.mesh->projectPoint( element, 1.e-10f ) )
                            {
                                trimline_.push_back( meshProjectionResult.mtp( data_.mesh->topology ) );
                            }
                            else
                                Logs::error(
                                    "Unable to project point {}:{}:{} onto JawScan while loading the Trimline",
                                    element[0], element[1], element[2] );
                        }
                    }
                    else
                    {
                        // SP:: This is correct, trimline does not setup yet. Nothing to do.
                    }
                }
                else
                    Logs::error( "Unable to convert the TrimLine points while loading" );
            }
        }
    }
}

GeometryDataUpdater::ValidationResult JawScan::validateDataForSerialize_() const
{
    auto validationResult = DentalMeshObject::validateDataForSerialize_();

    for ( const auto& toothArea : teethArea_ )
    {
        emplace_back_opt(
            validationResult,
            GeometryDataUpdater::faceBitSetSerializeValidation(
                teethArea_[toothArea.id()], meshPtr()->topology,
                std::string( MLHelpers::typeName( *this ) ) + "::teethArea_" ) );
    }

    return validationResult;
}

void JawScan::onGeometryChanged( const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup )
{
    if ( backup )
    {
        if ( const auto data = std::dynamic_pointer_cast<JawScan::DentalData>( backup->dentalData ) )
        {
            // we want to protect from corruption dental data while mesh changing and we restore dental data before
            // geometry changed (this code may be removed later after all the problems with unauthorized data
            // modification are resolved.)
            trimline_ = data->trimline;
            teethArea_ = data->teethArea;
            teethAreaPoints_ = data->teethAreaPoints;
            teethAreaIsOrderedContours_ = data->teethAreaIsOrderedContours;

            if ( backup->meshBeforeChanges && *backup->meshBeforeChanges != *meshPtr() )
            {
                GeometryDataUpdater::GeometryUpdaterData geometryUpdaterData{ *backup->meshBeforeChanges, *meshPtr() };
                GeometryDataUpdater::update( geometryUpdaterData, trimline_ );
                for ( auto it : teethArea_ )
                    GeometryDataUpdater::update( geometryUpdaterData, it.value() );
                for ( auto& toothArea : teethAreaPoints_ )
                    GeometryDataUpdater::update( geometryUpdaterData, toothArea.first );
            }
        }
    }
    DentalMeshObject::onGeometryChanged( backup );
}

std::shared_ptr<DentalMeshObject::DentalData> JawScan::cloneDentalData() const
{
    const auto data = std::make_shared<JawScan::DentalData>( std::move( *DentalMeshObject::cloneDentalData() ) );
    data->trimline = trimline_;
    data->teethAreaPoints = teethAreaPoints_;
    data->teethAreaIsOrderedContours = teethAreaIsOrderedContours_;
    data->teethArea = teethArea_;
    return data;
}

void JawScan::swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData )
{
    DentalMeshObject::swapDentalData( dentalData );
    if ( auto dentalJawScanData = std::dynamic_pointer_cast<JawScan::DentalData>( dentalData ) )
    {
        std::swap( teethArea_, dentalJawScanData->teethArea );
        std::swap( teethAreaPoints_, dentalJawScanData->teethAreaPoints );
        std::swap( teethAreaIsOrderedContours_, dentalJawScanData->teethAreaIsOrderedContours );
        std::swap( trimline_, dentalJawScanData->trimline );
    }
}

void JawScan::resetDentalData()
{
    DentalMeshObject::resetDentalData();
    teethArea_.clear();
    teethAreaPoints_.clear();
    teethAreaIsOrderedContours_.clear();
    trimline_.clear();
}

bool JawScan::isNeedCloneDentalDataBeforeGeometryChanged_()
{
    if ( DentalMeshObject::isNeedCloneDentalDataBeforeGeometryChanged_() )
        return true;

    if ( !teethArea_.empty() || !teethAreaPoints_.empty() || !trimline_.empty() || teethAreaIsOrderedContours_.empty() )
        return true;
    return false;
}

} // namespace DataModel
