#include "AttachmentPlacement.h"

#include "DataModel/AttachmentShape.h"
#include "DataModel/AttachmentsLibrary.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/Tooth.h"

#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/VectorUtils.h"

#include "MRMesh/MRConstants.h"
#include "MRMesh/MRMeshIntersect.h"

#include <algorithm>

namespace
{

using namespace AttachmentPresets;

// How far outside the tooth the ray starts, in millimetres past its own bounding box.
constexpr float cRayMargin = 1.f;

// The height the placement is measured from, along the occlusal axis of the tooth's own basis. What the
// preset leaves out is the default: halfway up the crown, no offset.
float sHeight( const Placement& placement, const MR::Box3f& crown )
{
    const float offset = placement.offset.value_or( 0.f );
    switch ( placement.anchor.value_or( Anchor::crownCenter ) )
    {
    case Anchor::cervical:
        return crown.min.z + offset;
    case Anchor::occlusal:
        return crown.max.z + offset;
    case Anchor::crownCenter:
    default:
        return crown.center().z + offset;
    }
}

// Movement along axis a mirrored pair of shapes is chosen by, as tooth makes it in its own axes - the unsigned
// decomposition (XfUtils::extractXf). Table of movements writes it signed per quadrant, switch of rotation sign
// included (XfUtils::extractXfSigned), and that sign is taken back off here: shape is one body on every tooth and
// answers a physical turn, not a number of the table. Rotation is counted clockwise seen from occlusal side, so that
// `positive` of a pair is the clockwise shape, as presets name it. An axis nothing names is a mistake in the
// configuration, which validate() reports as one; here it reads as no movement, so the pair falls to its positive
// shape rather than to a guess, and says so in the log.
float sAxisValue( const std::string& axis, const XfUtils::TransformValues& movement, const ToothID tooth )
{
    const auto named = std::ranges::find( axes(), axis, &Axis::key );
    if ( named != axes().end() )
    {
        // sign is its own inverse
        const float unsignedValue =
            float( XfUtils::getTransformValueSign( tooth.quadrant(), named->type ) ) * named->value( movement );
        // unsigned rotation is counterclockwise seen from occlusal side
        return named->type == XfUtils::TransformType::Rotation ? -unsignedValue : unsignedValue;
    }

    Logs::error( "AttachmentPlacement: the preset picks a shape by \"{}\", which is no axis", axis );
    return 0.f;
}

// shape that changes no volume would leave no trace on aligner: it adds
DataModel::Attachment::VolumeModificationType sRestrictModType(
    const DataModel::Attachment::VolumeModificationType type )
{
    return type == DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION
        ? DataModel::Attachment::VolumeModificationType::VOLUME_ADD
        : type;
}

std::shared_ptr<DataModel::AttachmentShape> sFindShape(
    const std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>>& libraries, const std::string& library,
    const std::string& shape )
{
    for ( const auto& lib : libraries )
    {
        if ( lib->getLibraryName() != library )
            continue;
        for ( const auto& candidate : lib->getShapes() )
        {
            if ( candidate->getShapeName() == shape )
                return candidate;
        }
    }
    return {};
}

// Log of automatic placement, at level of technical.Attachments.autoPlacementLogLevel; warn or error would only
// hide it, so they write at info, and "off" alone turns it off
class PlacementTrace
{
public:
    PlacementTrace()
    {
        const auto configured =
            MLHelpers::getConfig<spdlog::level::level_enum, "technical.Attachments.autoPlacementLogLevel">();
        level_ = std::min( configured, spdlog::level::info );
        on_ = configured != spdlog::level::off && Logs::isLevelEnabled( level_ );
    }

    bool on() const { return on_; }

    void line( const std::string& text ) const
    {
        switch ( level_ )
        {
        case spdlog::level::trace:
            Logs::trace( "{}", text );
            break;
        case spdlog::level::debug:
            Logs::debug( "{}", text );
            break;
        default:
            Logs::info( "{}", text );
        }
    }

    template <typename... Args>
    void result( const ToothID tooth, const fmt::format_string<Args...> format, Args&&... args ) const
    {
        if ( on_ )
            line(
                fmt::format(
                    "{} -> Result -> {}", autoPlacementLogPrefix( tooth ),
                    fmt::format( format, std::forward<Args>( args )... ) ) );
    }
private:
    spdlog::level::level_enum level_ = spdlog::level::info;
    bool on_ = false;
};

} // namespace

namespace AttachmentPlacement
{

MR::AffineXf3f frameFromSurface(
    const MR::Mesh& mesh, const MR::FaceId face, const MR::Vector3f& point, const MR::Vector3f& occlusalDir )
{
    // The shapes are symmetric about a plane, so the up direction matters; for one symmetric about an
    // axis the occlusal direction would not be needed at all.
    const MR::Vector3f out = GeometryUtils::getAverageSurfaceNormal( mesh, face, 1 );
    const MR::Vector3f up = VectorUtils::normalComponentOfTo( occlusalDir, out ).normalized();
    const MR::Vector3f right = MR::cross( up, out );

    // rotate the shape from its own axes onto these
    const MR::Matrix3f rotation = MR::Matrix3f::fromColumns( up, out, right ) *
        MR::Matrix3f::fromRows( DataModel::AttachmentDirs::upDir, DataModel::AttachmentDirs::outDir,
                                DataModel::AttachmentDirs::rightDir );
    return MR::AffineXf3f( rotation, point );
}

std::optional<MR::AffineXf3f> placementXf( const DataModel::Tooth& tooth, const Activator& activator )
{
    if ( !tooth.meshPtr() )
    {
        Logs::warn( "AttachmentPlacement: tooth {} has no mesh to place on", tooth.getToothID().fdi() );
        return std::nullopt;
    }

    const MR::Mesh& mesh = *tooth.meshPtr();
    const MR::AffineXf3f basis = tooth.getAnatomicalBasis();
    const MR::AffineXf3f toLocal = basis.inverse();

    // The crown alone decides the height: with the root in the box, the cervical end of a tooth
    // modelled with one would sit at the tip of the root, well under the gum.
    const auto& crownFaces = tooth.getCrownFaces();
    const MR::Box3f crown = mesh.computeBoundingBox( crownFaces ? &*crownFaces : nullptr, &toLocal );
    const MR::Box3f whole = mesh.computeBoundingBox( &toLocal );
    if ( !crown.valid() || !whole.valid() )
    {
        // An empty crown selection is the usual cause: the height is measured in that box.
        Logs::warn(
            "AttachmentPlacement: tooth {} has no bounding box to measure the height in", tooth.getToothID().fdi() );
        return std::nullopt;
    }

    const Placement placement = activator.position.value_or( Placement{} );
    const MR::Vector3f start = basis(
        MR::Vector3f(
            crown.center().x + placement.mesialOffset.value_or( 0.f ), whole.max.y + cRayMargin,
            sHeight( placement, crown ) ) );
    const MR::Vector3f direction = ( basis.A * MR::Vector3f( 0.f, -1.f, 0.f ) ).normalized();

    const auto hit = MR::rayMeshIntersect( mesh, MR::Line3f( start, direction ) );
    if ( !hit )
    {
        // The ray comes from outside the buccal side at the height the preset asks for, so a miss means
        // the crown does not reach that height - an offset past its end, most likely.
        Logs::warn(
            "AttachmentPlacement: tooth {} is not met by the ray at the height the preset asks for",
            tooth.getToothID().fdi() );
        return std::nullopt;
    }

    const MR::AffineXf3f frame = frameFromSurface( mesh, hit.proj.face, hit.proj.point, tooth.getOcclusalDirection() );
    if ( activator.orientation.value_or( Orientation::horizontal ) == Orientation::horizontal )
        return frame;

    // a vertical activator is the same shape stood on its end
    return MR::AffineXf3f(
        frame.A * MR::Matrix3f::rotation( DataModel::AttachmentDirs::toothDir, MR::PI2_F ), frame.b );
}

const std::string& shapeOf( const Activator& activator, const XfUtils::TransformValues& movement, const ToothID tooth )
{
    if ( !activator.shapeBySign )
        return activator.shape;

    const float value = sAxisValue( activator.shapeBySign->axis, movement, tooth );
    return value < 0.f ? activator.shapeBySign->negative : activator.shapeBySign->positive;
}

std::vector<ToothPlan> planByPreset(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const Preset& preset,
    const std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>>& libraries, const bool skipTeethWithAnyAttachment,
    const SnappingSettings& snappingSettings )
{
    std::vector<ToothPlan> plan;
    if ( !jawPair )
        return plan;
    const PlacementTrace trace;

    // presented on any stage: tooth treatment does not carry has nothing to be activated for
    for ( const auto& tooth : DataModel::getTeethPresented( jawPair, INT_MAX ) )
    {
        ToothPlan& toothPlan = plan.emplace_back();
        toothPlan.tooth = tooth.id();
        const auto movement = TeethTransforms::getToothDeltaTransform(
            jawPair, tooth.id(), TeethTransforms::ToothTransformDeltaMode::InitialToFinal );
        std::vector<std::string> checks;
        const auto activatorId = chooseActivator( preset, tooth.id(), movement, trace.on() ? &checks : nullptr );
        for ( const auto& line : checks )
            trace.line( line );
        if ( !activatorId )
        {
            trace.result( tooth.id(), "No attachment" );
            continue;
        }
        toothPlan.activator = *activatorId;

        const std::string name = activatorName( preset, *activatorId );
        const auto activator = preset.activators.find( *activatorId );
        if ( activator == preset.activators.end() )
        {
            trace.result( tooth.id(), "Skip attachment \"{}\": the preset defines no such activator", name );
            toothPlan.outcome = Outcome::UnknownActivator;
            continue;
        }

        // several attachments per tooth are normal, so only one this very activator left stops it; not by shape:
        // two activators may share shape and differ only by turn
        const auto attachments = DataModel::getAttachments( *tooth );
        if ( std::ranges::any_of(
                 attachments, [&]( const std::shared_ptr<DataModel::Attachment>& placed )
                 { return placed && placed->getAutoActivator() == *activatorId; } ) )
        {
            trace.result(
                tooth.id(), "Skip attachment \"{}\": the tooth already carries it from an earlier run", name );
            toothPlan.outcome = Outcome::AlreadyThere;
            continue;
        }

        // option is for jaw worked by hand: whatever stands on crown is someone's decision
        if ( skipTeethWithAnyAttachment &&
             std::ranges::any_of(
                 attachments, []( const std::shared_ptr<DataModel::Attachment>& placed ) { return !!placed; } ) )
        {
            trace.result(
                tooth.id(),
                "Skip attachment \"{}\": the tooth carries another attachment and \"Skip teeth that already have "
                "attachments\" is on",
                name );
            toothPlan.outcome = Outcome::CarryingOther;
            continue;
        }

        // preset may have renamed or dropped activator attachment remembers: no telling whether rule adds the same
        const auto stale = std::ranges::find_if(
            attachments,
            [&]( const std::shared_ptr<DataModel::Attachment>& placed )
            {
                return placed && placed->isPlacedAutomatically() &&
                    !preset.activators.contains( placed->getAutoActivator() );
            } );
        if ( stale != attachments.end() )
        {
            trace.result(
                tooth.id(), "Skip attachment \"{}\": the tooth keeps \"{}\" of a preset that no longer names it", name,
                ( *stale )->getAutoActivator() );
            toothPlan.outcome = Outcome::StaleActivator;
            toothPlan.staleActivator = ( *stale )->getAutoActivator();
            continue;
        }

        const auto shapeName = shapeOf( activator->second, movement, tooth.id() );
        const auto shape = sFindShape( libraries, activator->second.library, shapeName );
        if ( !shape )
        {
            Logs::warn(
                "Tooth {}: no shape '{}' in library '{}'", tooth.id().fdi(), shapeName, activator->second.library );
            trace.result(
                tooth.id(), "Skip attachment \"{}\": no loaded library \"{}\" holds the shape \"{}\"", name,
                activator->second.library, shapeName );
            toothPlan.outcome = Outcome::NoShape;
            toothPlan.library = activator->second.library;
            toothPlan.shapeName = shapeName;
            continue;
        }

        const auto xf = placementXf( **tooth, activator->second );
        if ( !xf || !( *tooth )->meshPtr() )
        {
            Logs::warn( "Tooth {}: nowhere to put '{}' on the crown", tooth.id().fdi(), shapeName );
            trace.result( tooth.id(), "Skip attachment \"{}\": nowhere to put it on the crown", name );
            toothPlan.outcome = Outcome::NoPlaceOnCrown;
            continue;
        }

        DataModel::AttachmentGeometry& geometry = toothPlan.geometry;
        geometry.mesh = shape->varMesh();
        geometry.shapeName = shape->getShapeName();
        geometry.libraryName = activator->second.library;
        geometry.autoActivator = *activatorId;
        geometry.checkExceptions = shape->getCheckExceptions();
        geometry.volumeModificationType =
            sRestrictModType( shape->getVolumeModificationParams().defaultVolumeModificationType );
        // as manual path does it: snapping decides how deep shape sits, frame built on crown how it is turned
        const MR::AffineXf3f snapped = snappedXf(
            { .shape = geometry.mesh.get(),
              .xf = *xf,
              .volumeModificationType = geometry.volumeModificationType,
              .snapTo = ( *tooth )->meshPtr() },
            snappingSettings );
        geometry.xf = MR::AffineXf3f( xf->A, snapped.b );
        toothPlan.outcome = Outcome::Place;

        if ( !trace.on() )
            Logs::info(
                "Tooth {}: placing '{}' of '{}' for activator '{}'", tooth.id().fdi(), geometry.shapeName,
                geometry.libraryName, *activatorId );
        trace.result(
            tooth.id(), "Setup attachment \"{}\": shape \"{}\" of library \"{}\"", name, geometry.shapeName,
            geometry.libraryName );
    }
    return plan;
}

} // namespace AttachmentPlacement
