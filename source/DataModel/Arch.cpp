#include "Arch.h"

#include "Case.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/ArchFormBSpline.h"
#include "Geometry/ArchFormOffset.h"
#include "Geometry/ArchFormPolynomial4.h"

#include "MRMesh/MRObjectFactory.h"

namespace
{

void sSerializeArchForm( const std::shared_ptr<IArchForm>& archForm, Json::Value& root )
{
    if ( const auto bezier3 = std::dynamic_pointer_cast<ArchFormBezier3>( archForm ) )
    {
        root["archType"] = "Bezier3";
        root["arch"] = MLHelpers::JsonReflection::serializeObject( *bezier3 );
    }
    else if ( const auto bspline = std::dynamic_pointer_cast<ArchFormBSpline>( archForm ) )
    {
        root["archType"] = "BSpline";
        root["arch"] = MLHelpers::JsonReflection::serializeObject( *bspline );
    }
    else if ( const auto polynomial4 = std::dynamic_pointer_cast<ArchFormPolynomial4>( archForm ) )
    {
        root["archType"] = "Polynomial4";
        root["arch"] = MLHelpers::JsonReflection::serializeObject( *polynomial4 );
    }
    else if ( const auto offset = std::dynamic_pointer_cast<ArchFormOffset>( archForm ) )
    {
        root["archType"] = "Offset";
        root["arch"]["offset"] = offset->getOffset();
        sSerializeArchForm( offset->getBaseArch(), root["arch"]["base"] );
    }
    else
    {
        Logs::error( "Arch: a form of an unknown type is not saved" );
    }
}

// Null for a type this build does not know, which a newer build may have saved.
std::shared_ptr<IArchForm> sDeserializeArchForm( const Json::Value& root )
{
    const std::string archType = root["archType"].asString();
    if ( archType == "Bezier3" )
        return std::make_shared<ArchFormBezier3>(
            MLHelpers::JsonReflection::deserializeObject<ArchFormBezier3>( root["arch"] ) );
    if ( archType == "BSpline" )
        return std::make_shared<ArchFormBSpline>(
            MLHelpers::JsonReflection::deserializeObject<ArchFormBSpline>( root["arch"] ) );
    if ( archType == "Polynomial4" )
        return std::make_shared<ArchFormPolynomial4>(
            MLHelpers::JsonReflection::deserializeObject<ArchFormPolynomial4>( root["arch"] ) );
    if ( archType == "Offset" )
    {
        auto baseArch = sDeserializeArchForm( root["arch"]["base"] );
        if ( !baseArch )
            return nullptr;
        return std::make_shared<ArchFormOffset>( std::move( baseArch ), root["arch"]["offset"].asFloat() );
    }
    if ( !archType.empty() )
        Logs::warn( "Arch: a form of the unknown type '{}' is not read", archType );
    return nullptr;
}

} // namespace

namespace DataModel
{

MR_ADD_CLASS_FACTORY( Arch )

std::shared_ptr<MR::Object> Arch::clone() const
{
    auto res = std::make_shared<Arch>( ProtectedStruct{}, *this );
    if ( arch_ )
        res->setArchForm( arch_->clone() );
    return res;
};

std::shared_ptr<MR::Object> Arch::shallowClone() const
{
    auto res = std::make_shared<Arch>( ProtectedStruct{}, *this );
    if ( arch_ )
        res->setArchForm( arch_ );
    return res;
}

void Arch::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<Arch>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void Arch::serializeFields_( Json::Value& root ) const
{
    if ( SerializationGuard::serializeMRmetadataEnabled() )
        MR::ObjectLines::serializeFields_( root );

    root["Name"] = name_;
    root["Type"].append( typeName() );

    if ( arch_ )
        sSerializeArchForm( arch_, root );
}

void Arch::deserializeFields_( const Json::Value& root )
{
    MR::ObjectLines::deserializeFields_( root );

    name_ = root["Name"].asString();

    arch_ = sDeserializeArchForm( root );

    setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
}

void Arch::setArchForm( const std::shared_ptr<IArchForm>& arch )
{
    arch_ = arch;
    auto polyline = arch->buildPolyline();
    setPolyline( polyline );
}

} // namespace DataModel
