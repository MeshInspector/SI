#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "JawType.h"
#include "RealGingivaTrimline.h"

#include <optional>

namespace DataModel
{

class GingivaScan : public DentalMeshObject
{
public:
    DATAMODEL_API GingivaScan();
    GingivaScan( GingivaScan&& ) noexcept = default;
    GingivaScan& operator=( GingivaScan&& ) noexcept = default;
    virtual ~GingivaScan() = default;

    constexpr static const char* TypeName() noexcept { return "GingivaScan"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    GingivaScan( ProtectedStruct, const GingivaScan& obj ) : GingivaScan( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    const JawType getJawType() const;

    // The edited or applied cutting line of the real gingiva; nothing until one is edited or applied.
    const std::optional<RealGingivaTrimline>& getRealGingivaTrimline() const { return realGingivaTrimline_; }
    void setRealGingivaTrimline( RealGingivaTrimline trimline ) { realGingivaTrimline_ = std::move( trimline ); }
    void resetRealGingivaTrimline() { realGingivaTrimline_.reset(); }
    // Moves the kept line along with the scan's mesh.
    DATAMODEL_API void applyXfToRealGingivaTrimline( const MR::AffineXf3f& xf );
protected:
    GingivaScan( const GingivaScan& ) = default;

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& ) override;
private:
    std::optional<RealGingivaTrimline> realGingivaTrimline_;
};

} // namespace DataModel
