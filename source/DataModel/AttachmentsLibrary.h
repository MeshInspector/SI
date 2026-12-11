#pragma once

#include "AttachmentShape.h"
#include "DentalObject.h"

namespace DataModel
{

class AttachmentsLibrary : public DentalObject
{
public:
    AttachmentsLibrary() = default;
    AttachmentsLibrary( AttachmentsLibrary&& ) noexcept = default;
    AttachmentsLibrary& operator=( AttachmentsLibrary&& ) noexcept = default;
    virtual ~AttachmentsLibrary() = default;

    constexpr static const char* TypeName() noexcept { return "AttachmentsLibrary"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    AttachmentsLibrary( ProtectedStruct, const AttachmentsLibrary& obj ) : AttachmentsLibrary( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    DATAMODEL_API void setLibraryName( const std::string& libraryName ) { libraryName_ = libraryName; }
    DATAMODEL_API const std::string& getLibraryName() const { return libraryName_; }

    DATAMODEL_API std::vector<std::shared_ptr<AttachmentShape>> getShapes();
    DATAMODEL_API void addShape( std::shared_ptr<AttachmentShape> shape );
protected:
    AttachmentsLibrary( const AttachmentsLibrary& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    std::string libraryName_;
};

} // namespace DataModel
