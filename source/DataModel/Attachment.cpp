#include "Attachment.h"

#include "Case.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

namespace
{

constexpr char XF_FROM_SHAPE[] = "XfFromShape";
constexpr char SHAPE_NAME[] = "ShapeName";
constexpr char LIBRARY_NAME[] = "LibraryName";
constexpr char ATTACHMENT_DATA[] = "AttachmentData";
constexpr char CHECK_EXCEPTIONS[] = "CheckExceptions";

} // namespace

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Attachment )

MR::Expected<std::string> Attachment::connectionTypeToString( ConnectionType type )
{
    switch ( type )
    {
    case DataModel::Attachment::Buccal:
        return "Buccal";
    case DataModel::Attachment::Lingual:
        return "Lingual";
    default:
        break;
    }
    return MR::unexpected( "Unknown connection type" );
}

Attachment::Attachment( const Attachment& other ) : DentalMeshObject( other )
{
    attachmentData_ = other.attachmentData_;
    checkExceptions_ = other.checkExceptions_;
    // a copy comes with an empty signal (MR::Signal copies none of the slots), so it listens anew
    connectXfFromShape_();
}

Attachment::Attachment()
{
    this->setFlatShading( true );
    connectXfFromShape_();
}

void Attachment::connectXfFromShape_()
{
    // Signal for changing only local xf would be more suitable here but it is not available.
    xfChangeConnection_ = this->worldXfChangedSignal.connect( [this]() { attachmentData_.xfFromShape = this->xf(); } );
}

Attachment::~Attachment()
{
    xfChangeConnection_.disconnect();
}

std::shared_ptr<MR::Object> Attachment::clone() const
{
    auto res = std::make_shared<Attachment>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> Attachment::shallowClone() const
{
    auto res = std::make_shared<Attachment>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void Attachment::setVolumeModificationType( VolumeModificationType type )
{
    attachmentData_.volumeModificationType = type;
}

bool Attachment::isAvailableOnStage( const int stageIndex ) const
{
    const AvailabilityRange& range = attachmentData_.availabilityRange;
    return range.stageStart <= stageIndex && stageIndex <= range.stageEnd;
}

void Attachment::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Attachment>() )
    {
        std::swap<Attachment>( *this, *otherObject );
        // Object::swap gives each object its signal back, slots included; the handle goes with its slot
        std::swap( xfChangeConnection_, otherObject->xfChangeConnection_ );
    }
    else
    {
        assert( false );
    }
};

const std::string& Attachment::getAutoActivator() const
{
    static const std::string placedByHand;
    return attachmentData_.autoActivator ? *attachmentData_.autoActivator : placedByHand;
}

void Attachment::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );
    root[ATTACHMENT_DATA] = MLHelpers::JsonReflection::serializeObject( attachmentData_ );
    if ( checkExceptions_.any() )
        root[CHECK_EXCEPTIONS] = checkExceptions_.toJson();
}

void Attachment::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );

    if ( DeserializationGuard::getDataModelVersion() >= 4 )
    {
        MLHelpers::JsonReflection::deserializeObject( attachmentData_, root[ATTACHMENT_DATA] );
    }
    else
    {
        if ( root.isMember( ATTACHMENT_DATA ) )
        {
            MLHelpers::JsonReflection::deserializeObject( attachmentData_, root[ATTACHMENT_DATA] );
        }
        else
        {
            // older cases compatibility (02.07.2025)
            // As we have no near to real cases this can be deleted soon.
            MLHelpers::JsonReflection::deserializeObject( attachmentData_.xfFromShape, root[XF_FROM_SHAPE] );
            MLHelpers::JsonReflection::deserializeObject( attachmentData_.shapeName, root[SHAPE_NAME] );
            MLHelpers::JsonReflection::deserializeObject( attachmentData_.libraryName, root[LIBRARY_NAME] );
        }
    }
    if ( root.isMember( CHECK_EXCEPTIONS ) )
        checkExceptions_ = AttachmentCheckExceptions::fromJson( root[CHECK_EXCEPTIONS], "Attachment check exceptions" );
    setXf( attachmentData_.xfFromShape );
}

} // namespace DataModel
