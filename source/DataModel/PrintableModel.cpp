#include "PrintableModel.h"

#include "Case.h"
#include "DataModelUtils.h"

#include "Geometry/GeometryDataUpdater.h"
#include "Geometry/GeometryDumper.h"

#include "Settings/global_config.h"
#include "Utils/JsonReflections.h"
#include "Utils/Logs.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRObjectFactory.h"
#include "MRMesh/MRRegionBoundary.h"

#include <fmt/format.h>

// #pragma optimize( "", off )

namespace DataModel
{

float getCreasesAngleFromPlanar()
{
    return MLHelpers::getConfig<float, "technical.Export.CreasesAngleFromPlanar">();
}

float PrintableModel::getMeshAssociationMaxDistance()
{
    return MLHelpers::getConfig<float, "technical.Export.MeshAssociationMaxDistance">();
}

MR_ADD_CLASS_FACTORY( PrintableModel )

PrintableModel::PrintableModel()
{
    setLocked( true );
}

std::shared_ptr<MR::Object> PrintableModel::clone() const
{
    auto res = std::make_shared<PrintableModel>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> PrintableModel::shallowClone() const
{
    auto res = std::make_shared<PrintableModel>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

MR::FaceBitSet PrintableModel::getAllowedRegionForTrimline() const
{
    if ( !meshPtr() )
        return {};
    // inner shell lets a point snap through a hollow wall; engraving and the fixture base perturb the surface it rides
    return meshPtr()->topology.getValidFaces() - regions_.inner - regions_.labelOnGingiva - regions_.labelOnTooth -
        regions_.fixtureLabels - regions_.fixtureBase;
}

std::vector<MR::MeshTriPoint> PrintableModel::getTrimline() const
{
    std::vector<MR::MeshTriPoint> trimline;
    if ( !meshPtr() )
    {
        return {};
    }
    trimline.reserve( trimlinePoints_.size() );
    const MR::FaceBitSet allowedRegion = getAllowedRegionForTrimline();
    for ( const auto& p : trimlinePoints_ )
    {
        const auto projection = MR::findProjection( p, MR::MeshPart{ *meshPtr(), &allowedRegion } );
        if ( projection.proj.face.valid() )
        {
            trimline.emplace_back( projection.mtp( meshPtr()->topology ) );
        }
        else
        {
            Logs::error( "Failed to transform Vector3f to MeshTriPoint Trimline; objectName: {}", name_ );
            return {};
        }
    }
    return trimline;
}

void PrintableModel::setTrimline( const std::vector<MR::MeshTriPoint>& trimline )
{
    trimlinePoints_.clear();
    trimlinePoints_.reserve( trimline.size() );

    // Guard against MTPs whose edge id refers to topology that is not present on the current mesh
    // (e.g. produced against a different/older mesh, or a default-constructed sentinel from a producer
    // that fell through with empty input). triPoint() ultimately calls getLeftTriVerts() which has no
    // bounds check and crashes for invalid edges. We skip such MTPs and log a sample so the producer
    // can be tracked down.
    const auto& topology = meshPtr()->topology;
    const size_t edgeCapacity = topology.edgeSize();
    size_t skipped = 0;
    int firstBadIdx = -1;
    int firstBadEdgeId = -1;

    for ( size_t i = 0; i < trimline.size(); ++i )
    {
        const MR::MeshTriPoint& tp = trimline[i];
        const int edgeIdInt = tp.e.valid() ? int( tp.e ) : -1;
        const bool edgeInRange = edgeIdInt >= 0 && static_cast<size_t>( edgeIdInt ) < edgeCapacity;
        const bool hasLeftFace = edgeInRange && topology.left( tp.e ).valid();
        if ( !hasLeftFace )
        {
            if ( firstBadIdx < 0 )
            {
                firstBadIdx = static_cast<int>( i );
                firstBadEdgeId = edgeIdInt;
            }
            ++skipped;
            continue;
        }
        trimlinePoints_.emplace_back( meshPtr()->triPoint( tp ) );
    }

    if ( skipped > 0 )
    {
        Logs::error(
            "PrintableModel::setTrimline: skipped {} of {} invalid MeshTriPoints (first bad index={} edgeId={}); "
            "objectName={} meshFaces={} meshEdges={}",
            skipped, trimline.size(), firstBadIdx, firstBadEdgeId, name_, topology.getValidFaces().count(),
            edgeCapacity );
    }
}

void PrintableModel::setTrimlinePoints( const std::vector<MR::Vector3f>& points )
{
    trimlinePoints_ = points;
}

void PrintableModel::onGeometryChanged( const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup )
{
    onPrintableModelGeometryChanged( backup, 0.0f );
}

void PrintableModel::onPrintableModelGeometryChanged(
    const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup, const float additionalAssociationDistance )
{
    if ( backup )
    {
        if ( const auto data = std::dynamic_pointer_cast<PrintableModel::DentalData>( backup->dentalData ) )
        {
            // we want to protect from corruption dental data while mesh changing and we restore dental data before
            // geometry changed (this code may be removed later after all the problems with unauthorized data
            // modification are resolved.)
            regions_ = data->regions;
            setTrimlinePoints( data->trimlinePoints );

            if ( backup->meshBeforeChanges && *backup->meshBeforeChanges != *meshPtr() )
                associateDataToNewMesh_( backup->meshBeforeChanges, additionalAssociationDistance );
        }
    }

    DentalMeshObject::onGeometryChanged( backup );
}

void PrintableModel::updatePrintableModelMeshWithGeometry(
    const std::shared_ptr<MR::Mesh>& mesh, const float additionalAssociationDistance )
{
    const auto data = beforeGeometryChange();
    setMesh( mesh );
    onPrintableModelGeometryChanged( data, additionalAssociationDistance );

    updateBitSets_();
}

void PrintableModel::setRegions( const PrintableModelRegions& regions )
{
    regions_ = regions;

    updateBitSets_();
}

void PrintableModel::updateProtectedRegion_()
{
    if ( getMeshProtectedPropertyType() != MeshProtectedPropertyType::Region )
        return;

    if ( !meshPtr() )
        return;

    MR::FaceBitSet protectedRegion =
        ( regions_.bottom | regions_.labelOnGingiva | regions_.labelOnTooth | regions_.fixtureBase |
          regions_.fixtureLabels );
    protectedRegion &= meshPtr()->topology.getValidFaces(); // validation

    if ( getProtectedRegion() != protectedRegion )
    {
        DentalMeshObject::setProtectedRegion( protectedRegion );
        Logs::debug( "Update printable model protected region." );
    }
}

void PrintableModel::updateBitSets_()
{
    updateCreases_();
    updateProtectedRegion_();
}

std::shared_ptr<DentalMeshObject::DentalData> PrintableModel::cloneDentalData() const
{
    const auto data = std::make_shared<PrintableModel::DentalData>( std::move( *DentalMeshObject::cloneDentalData() ) );
    data->regions = regions_;
    data->trimlinePoints = trimlinePoints_;
    return data;
}

void PrintableModel::swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData )
{
    DentalMeshObject::swapDentalData( dentalData );
    if ( auto dentalPrintableModelData = std::dynamic_pointer_cast<PrintableModel::DentalData>( dentalData ) )
    {
        std::swap( regions_, dentalPrintableModelData->regions );

        std::swap( trimlinePoints_, dentalPrintableModelData->trimlinePoints );
        setTrimlinePoints( trimlinePoints_ );
    }
}

bool PrintableModel::isNeedCloneDentalDataBeforeGeometryChanged_()
{
    return true;
}

void PrintableModel::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<PrintableModel>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void PrintableModel::deserializeFieldsDental_( const Json::Value& root )
{
    DentalMeshObject::deserializeFieldsDental_( root );
    if ( root.isMember( "TeethFaces" ) )
    {
        regions_.crowns =
            MLHelpers::JsonReflection::deserializeObject<DentalContainer<MR::FaceBitSet>>( root["TeethFaces"] );
    }
    if ( root.isMember( "AttachmentsFaces" ) )
    {
        regions_.attachments =
            MLHelpers::JsonReflection::deserializeObject<DentalContainer<MR::FaceBitSet>>( root["AttachmentsFaces"] );
    }
    // absent in a case saved before it was kept: the region stays empty there, as it was on load before
    if ( root.isMember( "InterproximalFaces" ) )
    {
        regions_.interproximal =
            MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["InterproximalFaces"] );
    }
    if ( root.isMember( "FillersFaces" ) )
    {
        regions_.fillers = MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["FillersFaces"] );
    }
    if ( root.isMember( "BottomFaces" ) )
    {
        regions_.bottom = MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["BottomFaces"] );
    }
    if ( root.isMember( "LabelFaces" ) )
    {
        regions_.labelOnGingiva = MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["LabelFaces"] );
    }
    if ( root.isMember( "LabelOnToothFaces" ) )
    {
        regions_.labelOnTooth =
            MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["LabelOnToothFaces"] );
    }
    if ( root.isMember( "InnerFaces" ) )
    {
        regions_.inner = MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["InnerFaces"] );
    }
    if ( root.isMember( "FixtureBase" ) )
    {
        regions_.fixtureBase = MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["FixtureBase"] );
    }
    if ( root.isMember( "FixtureLabels" ) )
    {
        regions_.fixtureLabels = MLHelpers::JsonReflection::deserializeObject<MR::FaceBitSet>( root["FixtureLabels"] );
    }

    if ( root.isMember( "Trimline" ) )
    {
        std::vector<MR::Vector3f> trimlinePoints =
            MLHelpers::JsonReflection::deserializeObject<std::vector<MR::Vector3f>>( root["Trimline"] );
        setTrimlinePoints( trimlinePoints );
    }

    // Absent in older cases, and false suits them: their contour came from the pipeline.
    if ( root.isMember( "TrimlineEdited" ) && root["TrimlineEdited"].isBool() )
    {
        trimlineEdited_ = root["TrimlineEdited"].asBool();
    }

    if ( root.isMember( "HasFillers" ) && root["HasFillers"].isBool() )
    {
        hasFillers_ = root["HasFillers"].asBool();
    }

    if ( root.isMember( "ModelType" ) )
    {
        MLHelpers::JsonReflection::deserializeObject( modelType_, root["ModelType"] );
    }
    else if ( root.isMember( "IsHollow" ) && root["IsHollow"].isBool() ) // to support old cases
    {
        // 0 - false - Solid
        // 1 - true - HollowOpen - default hollow option
        bool isHollow = root["IsHollow"].asBool();
        modelType_ = PrintableModelType( isHollow );
    }

    if ( root.isMember( "IsLabeled" ) && root["IsLabeled"].isBool() )
    {
        hasLabelOnGingiva_ = root["IsLabeled"].asBool();
    }

    // TODO: move const char*

    if ( root.isMember( "IsLabeledOnTooth" ) && root["IsLabeledOnTooth"].isBool() )
    {
        hasLabelOnTooth_ = root["IsLabeledOnTooth"].asBool();
    }

    if ( root.isMember( "IsWithFixtureBase" ) && root["IsWithFixtureBase"].isBool() )
    {
        hasFixtureBase_ = root["IsWithFixtureBase"].asBool();
    }

    if ( !root["xf"].empty() )
    {
        MR::AffineXf3f xf;
        MLHelpers::JsonReflection::deserializeObject( xf, root["xf"] );
        setXf( xf );
    }

    if ( !root["basis"].empty() )
    {
        MLHelpers::JsonReflection::deserializeObject( basis_, root["basis"] );
    }

    updateBitSets_();

    setVisible( false ); // printable model should be shown only in export plugin
}

void PrintableModel::serializeFields_( Json::Value& root ) const
{
    DentalMeshObject::serializeFields_( root );
    root["Type"].append( PrintableModel::TypeName() );

    root["TeethFaces"] = MLHelpers::JsonReflection::serializeObject( regions_.crowns );
    root["AttachmentsFaces"] = MLHelpers::JsonReflection::serializeObject( regions_.attachments );
    root["InterproximalFaces"] = MLHelpers::JsonReflection::serializeObject( regions_.interproximal );
    root["FillersFaces"] = MLHelpers::JsonReflection::serializeObject( regions_.fillers );
    root["BottomFaces"] = MLHelpers::JsonReflection::serializeObject( regions_.bottom );
    root["LabelFaces"] =
        MLHelpers::JsonReflection::serializeObject( regions_.labelOnGingiva ); // TODO: change considering old
    root["LabelOnToothFaces"] = MLHelpers::JsonReflection::serializeObject( regions_.labelOnTooth );
    root["InnerFaces"] = MLHelpers::JsonReflection::serializeObject( regions_.inner );
    root["FixtureBase"] = MLHelpers::JsonReflection::serializeObject( regions_.fixtureBase );
    root["FixtureLabels"] = MLHelpers::JsonReflection::serializeObject( regions_.fixtureLabels );

    root["Trimline"] = MLHelpers::JsonReflection::serializeObject( trimlinePoints_ );
    root["TrimlineEdited"] = trimlineEdited_;

    root["HasFillers"] = hasFillers_;
    root["ModelType"] = MLHelpers::JsonReflection::serializeObject( modelType_ );
    root["IsLabeled"] = hasLabelOnGingiva_;
    root["IsLabeledOnTooth"] = hasLabelOnTooth_;
    root["IsWithFixtureBase"] = hasFixtureBase_;

    root["xf"] = MLHelpers::JsonReflection::serializeObject( xf() );
    root["basis"] = MLHelpers::JsonReflection::serializeObject( basis_ );
}

GeometryDataUpdater::ValidationResult PrintableModel::validateDataForSerialize_() const
{
    auto validationResult = DentalMeshObject::validateDataForSerialize_();

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.bottom, meshPtr()->topology, std::string( MLHelpers::typeName( *this ) ) + "::regions_.bottom" ) );

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.interproximal, meshPtr()->topology,
            std::string( MLHelpers::typeName( *this ) ) + "::regions_.interproximal" ) );

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.fillers, meshPtr()->topology,
            std::string( MLHelpers::typeName( *this ) ) + "::regions_.fillers" ) );

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.fixtureBase, meshPtr()->topology,
            std::string( MLHelpers::typeName( *this ) ) + "::regions_.fixtureBase" ) );

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.fixtureLabels, meshPtr()->topology,
            std::string( MLHelpers::typeName( *this ) ) + "::regions_.fixtureLabels" ) );

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.inner, meshPtr()->topology, std::string( MLHelpers::typeName( *this ) ) + "::regions_.inner" ) );

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.labelOnGingiva, meshPtr()->topology,
            std::string( MLHelpers::typeName( *this ) ) + "::regions_.labelOnGingiva" ) );

    emplace_back_opt(
        validationResult,
        GeometryDataUpdater::faceBitSetSerializeValidation(
            regions_.labelOnTooth, meshPtr()->topology,
            std::string( MLHelpers::typeName( *this ) ) + "::regions_.labelOnTooth" ) );

    for ( const auto& crown : regions_.crowns )
    {
        emplace_back_opt(
            validationResult,
            GeometryDataUpdater::faceBitSetSerializeValidation(
                regions_.crowns[crown.id()], meshPtr()->topology,
                std::string( MLHelpers::typeName( *this ) ) +
                    "::regions_.crowns::" + std::to_string( crown.id().fdi() ) ) );
    }

    for ( const auto& attachment : regions_.attachments )
    {
        emplace_back_opt(
            validationResult,
            GeometryDataUpdater::faceBitSetSerializeValidation(
                regions_.attachments[attachment.id()], meshPtr()->topology,
                std::string( MLHelpers::typeName( *this ) ) +
                    "::regions_.attachments::" + std::to_string( attachment.id().fdi() ) ) );
    }

    return validationResult;
}

std::pair<MR::Mesh, PrintableModelRegions> PrintableModel::makePackedCopy() const
{
    MR::Mesh packedMesh = *meshPtr();
    MR::FaceMap oldToNew;
    packedMesh.pack( &oldToNew );

    auto remap = [&]( MR::FaceBitSet& bs )
    {
        MR::FaceBitSet dst( packedMesh.topology.faceSize() );
        for ( auto f : bs )
        {
            const MR::FaceId newId = oldToNew[f];
            if ( newId.valid() )
                dst.set( newId );
        }
        bs = std::move( dst );
    };
    PrintableModelRegions packedRegions = regions_;
    packedRegions.update( remap );

    return { std::move( packedMesh ), std::move( packedRegions ) };
}

void PrintableModel::associateDataToNewMesh_(
    const std::shared_ptr<MR::Mesh>& oldMesh, const float additionalAssociationDistance )
{
    if ( !meshPtr() )
        return;

    regions_ = remapPrintableModelRegions(
        std::move( regions_ ), *oldMesh, *meshPtr(), modelType_, additionalAssociationDistance );

    if ( additionalAssociationDistance > 0.0f )
        trimlinePoints_ = projectTrimlinePoints( trimlinePoints_, *meshPtr() );

    setTrimlinePoints( trimlinePoints_ );
}

void PrintableModel::updateCreases_()
{
    if ( !meshPtr() )
    {
        return;
    }

    MR::FaceBitSet attachmentsFaces;
    for ( const auto& attachmentIt : regions_.attachments )
        attachmentsFaces |= *attachmentIt;

    MR::FaceBitSet region =
        ( attachmentsFaces | regions_.bottom | regions_.labelOnGingiva | regions_.labelOnTooth | regions_.fixtureBase |
          regions_.fixtureLabels );
    region &= meshPtr()->topology.getValidFaces(); // validation

    const MR::UndirectedEdgeBitSet creases = region.any() ? MR::getIncidentEdges( meshPtr()->topology, region )
                                                          : meshPtr()->findCreaseEdges( getCreasesAngleFromPlanar() );

    if ( creases.any() )
        setCreases( creases );
}

void PrintableModel::onMeshChanged()
{
    if ( !isGeometryDirty() )
    {
        updateBitSets_();
        Logs::info( "Call updateBitSets" );
    }
}

} // namespace DataModel
