#pragma once

#include "AttachmentCheck.h"
#include "DentalMeshObject.h"

#include "MRMesh/MRAffineXf3.h"

namespace DataModel
{

// To think of: we may want to have this object without mesh.
// Instead we may save all case shapes in a special object.
// And here we can keep only info about shape and transform.
class Attachment : public DentalMeshObject
{
public:
    enum ConnectionType
    {
        Buccal,
        Lingual
    };
    DATAMODEL_API static MR::Expected<std::string> connectionTypeToString( ConnectionType type );
    DATAMODEL_API Attachment();
    Attachment( Attachment&& ) noexcept = default;
    Attachment& operator=( Attachment&& ) noexcept = default;
    virtual ~Attachment() override;

    constexpr static const char* TypeName() noexcept { return "Attachment"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Attachment( ProtectedStruct, const Attachment& obj ) : Attachment( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<MR::Object> shallowClone() const override;

    void setLibraryName( const std::string& libraryName ) { attachmentData_.libraryName = libraryName; }
    const std::string& getLibraryName() const { return attachmentData_.libraryName; }

    void setShapeName( const std::string& shapeName ) { attachmentData_.shapeName = shapeName; }
    const std::string& getShapeName() const { return attachmentData_.shapeName; }

    // No setter because all done automatically after regular setXf() via callback.
    // void setXfFromShape( const MR::AffineXf3f& xfFromShape ) { attachmentData_.xfFromShape = xfFromShape; }
    const MR::AffineXf3f& getXfFromShape() const { return attachmentData_.xfFromShape; }

    // Sometimes we do not need attachment an all stages of treatment.
    // If current stage is not within availability range
    // attachment should be hidden and ignored.
    // Default: available always.
    struct AvailabilityRange
    {
        // Availability range: [stageStart, stageEnd]
        // It seems to be more convenient to include both ends to availability range.
        // [3, 3] - means  attachment is only for step 3.
        int stageStart = 0;
        int stageEnd = std::numeric_limits<int>::max();

        auto operator<=>( const AvailabilityRange& ) const = default;
        MLHELPERS_REFLECTED(("stageStart", stageStart)("stageEnd", stageEnd))
    };

    // Each added attachment is expected to be doing one of following
    // volume modification (for aligner currently)
    enum class VolumeModificationType
    {
        NO_VOLUME_MODIFICATION,
        VOLUME_ADD,
        VOLUME_SUBTRACT
    };

    struct AttachmentData
    {
        // From library shape to position on tooth.
        // In general we expect consistently positioned shapes in attachments libraries
        MR::AffineXf3f xfFromShape;
        std::string shapeName; // library may have several shapes
        std::string libraryName; // We may have several libraries
        AvailabilityRange availabilityRange;
        VolumeModificationType volumeModificationType = VolumeModificationType::NO_VOLUME_MODIFICATION;
        // The activator of the preset that placed it; absent for one placed by hand and in a case saved
        // before the field existed. Optional because the reflection errors on anything else it misses.
        std::optional<std::string> autoActivator;

        MLHELPERS_REFLECTED(("xfFromShape", xfFromShape)("shapeName", shapeName)("libraryName", libraryName)("availabilityRange", availabilityRange)("volumeModificationType", volumeModificationType)("autoActivator", autoActivator))
    };

    void setAutoActivator( const std::string& activator ) { attachmentData_.autoActivator = activator; }
    // The one way in: an attachment placed by hand answers with an empty name, so nothing outside has to
    // know that the field may be absent.
    DATAMODEL_API const std::string& getAutoActivator() const;
    bool isPlacedAutomatically() const { return !getAutoActivator().empty(); }

    void setAvailabilityRange( const AvailabilityRange& availabilityRange )
    {
        attachmentData_.availabilityRange = availabilityRange;
    }
    const AvailabilityRange& getAvailabilityRange() const { return attachmentData_.availabilityRange; }

    // The checks it takes no part in; saved outside AttachmentData, so an older build still opens the case
    void setCheckExceptions( const AttachmentCheckExceptions& exceptions ) { checkExceptions_ = exceptions; }
    const AttachmentCheckExceptions& getCheckExceptions() const { return checkExceptions_; }

    DATAMODEL_API void setVolumeModificationType( VolumeModificationType type );
    VolumeModificationType getVolumeModificationType() const { return attachmentData_.volumeModificationType; }
    DATAMODEL_API bool isAvailableOnStage( const int stageIndex ) const;
protected:
    Attachment( const Attachment& );

    DATAMODEL_API bool allowsScalingXfByDefault_() const override { return true; }

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    // keeps xfFromShape equal to xf(): the field is what a case stores and what loading restores the position from
    void connectXfFromShape_();

    AttachmentData attachmentData_;
    AttachmentCheckExceptions checkExceptions_;
    boost::signals2::connection xfChangeConnection_;
};

// What automatic placement puts on a tooth: shape of a library, where it sits, activator that asked for it.
// makeAttachment makes the object from it
struct AttachmentGeometry
{
    std::shared_ptr<MR::Mesh> mesh;
    std::string shapeName;
    std::string libraryName;
    std::string autoActivator;
    AttachmentCheckExceptions checkExceptions;
    MR::AffineXf3f xf;
    Attachment::VolumeModificationType volumeModificationType = Attachment::VolumeModificationType::VOLUME_ADD;
};

} // namespace DataModel
