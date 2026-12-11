#include "FillerData.h"

#include "Case.h"
#include "Jaw.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( FillerData )

FillerData::FillerData( const FillerData& other ) : DentalObject( other )
{
    toothPairId_ = other.toothPairId_;
    data = other.data;
}

std::shared_ptr<MR::Object> FillerData::clone() const
{
    auto res = std::make_shared<FillerData>( ProtectedStruct{}, *this );
    return res;
};

const DataModel::ToothPairId& FillerData::getToothPairId() const
{
    return toothPairId_;
}

void FillerData::setToothPairId( const ToothPairId& toothPairId )
{
    if ( !( toothPairId.toothId < toothPairId.nextToothId ) )
    {
        MLHelpers::fatalError( "Incorrect order of ids in pair " );
    }

    if ( toothPairId.toothId.jawType() != toothPairId.nextToothId.jawType() )
    {
        MLHelpers::fatalError( "Provided ids are not from the same jaw" );
    }
    toothPairId_ = toothPairId;
}

const JawType FillerData::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void FillerData::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<FillerData>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void FillerData::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );

    root["ToothPairID"] = MLHelpers::JsonReflection::serializeObject( toothPairId_ );
    root["Data"] = MLHelpers::JsonReflection::serializeObject( data );
}

void FillerData::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );

    MLHelpers::JsonReflection::deserializeObject( toothPairId_, root["ToothPairID"] );

    if ( root.isMember( "Data" ) )
    {
        // a case saved before may hold members since dropped and lack ones since added
        if ( DeserializationGuard::getDataModelVersion() >= StrictReflectionDataModelVersion )
            MLHelpers::JsonReflection::deserializeObject( data, root["Data"] );
        else
            MLHelpers::JsonReflection::deserializeObject<
                MLHelpers::JsonReflection::Flags::allowUnusedItems |
                MLHelpers::JsonReflection::Flags::allowMissingItems>( data, root["Data"] );
    }
}

} // namespace DataModel
