#pragma once
#include "exports.h"

#include "Utils/Logs.h"

#include "MRMesh/MRMeshFwd.h"

#include <optional>
#include <variant>

namespace MR
{
struct Mesh;
}

namespace GeometryDataUpdater
{

struct GeometryUpdaterData
{
    const MR::Mesh& oldMesh;
    const MR::Mesh& newMesh;
    std::shared_ptr<MR::FaceBitSet> deletedFacesOnOldMesh = nullptr;
    std::shared_ptr<MR::FaceBitSet> createdFacesOnNewMesh = nullptr;
};

GEOMETRY_API void update( GeometryUpdaterData& data, MR::FaceBitSet& faces );
GEOMETRY_API void update( GeometryUpdaterData& data, std::vector<MR::MeshTriPoint>& faces );
GEOMETRY_API void update( GeometryUpdaterData& data, std::vector<MR::Vector3f>& points );

GEOMETRY_API void updateCheckNormals( GeometryUpdaterData& data, MR::FaceBitSet& faces, float maxDist = 1.0 );

// add element to container in case of optional if not std::nullopt
template <typename ContainerT, typename OptT>
inline void emplace_back_opt( ContainerT& c, std::optional<OptT>&& opt )
{
    if ( opt )
        c.emplace_back( std::move( *opt ) );
}

template <typename FieldT>
struct MemberFix
{
    const FieldT& member;
    FieldT newValue;
};
using MemberFixFaceBitSet = MemberFix<MR::FaceBitSet>;
using MemberFixVertBitSet = MemberFix<MR::VertBitSet>;

using AnyMemberFix = std::variant<MemberFixFaceBitSet, MemberFixVertBitSet>;
using ValidationResult = std::vector<AnyMemberFix>;

// Check vertBitSet or  FaceBitSet in case of bitset is correct return `true`, else print log and return `false`
GEOMETRY_API std::optional<MemberFixVertBitSet> vertBitSetSerializeValidation(
    const MR::VertBitSet& vbs, const MR::MeshTopology& topology, const std::string& errorMsg );
GEOMETRY_API std::optional<MemberFixFaceBitSet> faceBitSetSerializeValidation(
    const MR::FaceBitSet& fbs, const MR::MeshTopology& topology, const std::string& errorMsg );

GEOMETRY_API void applyValidationFixes( GeometryDataUpdater::ValidationResult&& validations );

} // namespace GeometryDataUpdater
