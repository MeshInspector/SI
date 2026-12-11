#pragma once
#include "exports.h"

#include "DentalMaterial.h"

#include "Geometry/GeometryDataUpdater.h"

#include "MRMesh/MRObjectMesh.h"
namespace MR
{
struct Mesh;
}
namespace DataModel

{
// SP:: looks like this should be bit-field enum
enum class DATAMODEL_CLASS MeshProtectedPropertyType
{
    None = 0, // no protection from editing
    Vertices = 1, // SP:: Strange option... Protect vertex means full protection, IMHO.
    Topology = 2,
    Region = 3,
    Full = 4, // mesh locked for editing
};

class DentalMeshObject : public MR::ObjectMesh
{
public:
    DATAMODEL_API virtual ~DentalMeshObject();

    virtual const char* typeName() const override = 0;

    virtual std::shared_ptr<MR::Object> clone() const override = 0;
    virtual std::shared_ptr<Object> shallowClone() const override = 0;

    DATAMODEL_API virtual const std::shared_ptr<MR::Mesh>& varMesh() override;
    DATAMODEL_API virtual void setMesh( std::shared_ptr<MR::Mesh> mesh ) override;
    DATAMODEL_API virtual std::shared_ptr<MR::Mesh> updateMesh( std::shared_ptr<MR::Mesh> mesh ) override;
    // Never called: they put a whole ObjectMeshData in place past the lock of the case, the protection of the mesh and
    // LinksMeshesCounter; nothing of ours or of MeshLib calls them on a dental object - setMesh / updateMesh do it
    [[noreturn]] DATAMODEL_API virtual void setData( MR::ObjectMeshData&& data ) override;
    [[noreturn]] DATAMODEL_API virtual void updateData( MR::ObjectMeshData& data ) override;
    // The mesh as one more owner, read-only: for keeping it past the call or watching it through a weak_ptr.
    // Never data().mesh - the mesh is shared between objects, and that pointer lets it be changed under all of them.
    std::shared_ptr<const MR::Mesh> sharedMesh() const { return data().mesh; }
    DATAMODEL_API void cleanMesh(); // !! for cleanup in backup resets mesh object

    DATAMODEL_API virtual void setXf( const MR::AffineXf3f& xf, MR::ViewportId id = {} ) override;
    DATAMODEL_API virtual void resetXf( MR::ViewportId id = {} ) override;

    DATAMODEL_API bool isMeshNotProtectedForEditing() const;
    DATAMODEL_API bool isMeshFullProtectedForEditing() const;

    DATAMODEL_API virtual void setProtectedRegion( const MR::FaceBitSet& protectedRegion );
    DATAMODEL_API virtual MR::FaceBitSet getProtectedRegion() const;

    DATAMODEL_API void setMeshProtectedPropertyType( const MeshProtectedPropertyType type )
    {
        sculptingProtectedDentalMesh_.meshProtectedPropertyType = type;
    }
    DATAMODEL_API MeshProtectedPropertyType getMeshProtectedPropertyType() const
    {
        return sculptingProtectedDentalMesh_.meshProtectedPropertyType;
    }

    DATAMODEL_API void setDentalMaterial( const DentalMaterials::DentalMaterial& material );
    DATAMODEL_API DentalMaterials::DentalMaterial getDentalMaterial() const;

    // Rim halo marking the object out; runtime only, neither serialized nor cloned, empty means no glow
    DATAMODEL_API void setGlow( const DentalMaterials::GlowParams& glow );
    DATAMODEL_API void resetGlow();
    const std::optional<DentalMaterials::GlowParams>& getGlow() const { return glow_; }

    const std::optional<MR::MeshTexture>& getEnvMap() const { return envMap_; }
    void setEnvMap( const std::optional<MR::MeshTexture>& envMap )
    {
        envMap_ = envMap;
        dirtyEnvMap_ = true;
    }
    bool isDirtyEnvMap() const { return dirtyEnvMap_; }
    void resetDirtyEnvMap() const { dirtyEnvMap_ = false; }

    struct SculptingProtectedDentalMesh
    {
        MeshProtectedPropertyType meshProtectedPropertyType = MeshProtectedPropertyType::None;
        MR::FaceBitSet protectedRegion;
        MLHELPERS_REFLECTED( ("MeshProtectedPropertyType", meshProtectedPropertyType)("MeshProtectedRegion", protectedRegion) )
    };
    // struct for clone only dental data (not all data of object)
    struct DentalData
    {
        virtual ~DentalData() = default;
        SculptingProtectedDentalMesh sculptingProtectedDentalMesh;
    };
    struct DentalDataWithMesh
    {
        std::shared_ptr<MR::Mesh> meshBeforeChanges;
        std::shared_ptr<DentalMeshObject::DentalData> dentalData;
        enum ModificationType
        {
            PointsChanged, // only points coords are changed
            TopologyChanged, // deleted faces (verts) was only marked as deleted, new faces (verts) was pushed only
            NewMesh // all new
        } modificationType = TopologyChanged; // default for sculpting
    };
    DATAMODEL_API virtual std::shared_ptr<DentalMeshObject::DentalData> cloneDentalData() const;
    DATAMODEL_API virtual void swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData );
    DATAMODEL_API virtual void resetDentalData();

    [[nodiscard]] DATAMODEL_API virtual std::shared_ptr<DentalDataWithMesh> beforeGeometryChange();

    DATAMODEL_API virtual void onGeometryChanged( const std::shared_ptr<DentalDataWithMesh>& backup );

    // SP:: Use this method to update internal dental data in case if
    // no pack or any rebuild was applied to the mesh, i.e.
    // face (verts) numbers was not reused during operations, deleted faces (verts) was only marked as deleted, new
    // faces (verts) was pushed only. This method will use not-precise projection based algorithm for data transfering
    // from old deleted parts to new created parts of the mesh
    DATAMODEL_API void updateMeshWithPartiallyChangedGeometry( const std::shared_ptr<MR::Mesh>& mesh );

    // SP:: Use this method to update internal dental data in case if
    // rebuild operation was provided, like conversion to grid and back to mesh (voxel offset) or pack
    // or rebuild from scratch
    // This method will use not-precise projection based algorithm for all data transfer onto new mesh
    DATAMODEL_API void updateMeshWithNewGeometry( const std::shared_ptr<MR::Mesh>& mesh );

    DATAMODEL_API void setDirtyGeometry( const bool dirty ) { geometryDirty_ = dirty; }
    DATAMODEL_API bool isGeometryDirty() const { return geometryDirty_; }

    // todo: make setSharedModel_() public in base class
    MR::Expected<void> setSharedModel( const MR::Object& from );

    /// next block of members used only in backup process (for autosaving)

    DATAMODEL_API bool needBackup() const { return needBackup_; }
    DATAMODEL_API void setNeedBackup( bool need ) { needBackup_ = need; }
    // set true for backup when no need save model
    DATAMODEL_API void skipModelSerialization( const bool skip ) { skipModelSerialization_ = skip; }
    DATAMODEL_API bool isModelSerializationSkipped() const { return skipModelSerialization_; }
    DATAMODEL_API void markModelAsShared() { modelIsShared_ = true; }
    // set value for previous backup model
    DATAMODEL_API void setLinkToBackupModel( const std::string& linkToBackupModel )
    {
        linkToBackupModel_ = linkToBackupModel;
    }
    DATAMODEL_API const std::string& getLinkToModel() const { return linkToModel_; }
    DATAMODEL_API bool isXfChanging() const { return xfChanging_; }

    // Whether a (possibly non-uniform) scaling transform is meaningful for this object.
    // The per-type default comes from allowsScalingXfByDefault_(); subclasses that may carry a
    // scaling xf (Pontic, Attachment, Veneer) return true there. The default may be temporarily
    // overridden at runtime (e.g. for teeth while they are matched to a library or used as
    // veneers); the override wins over the default and is NOT serialized.
    DATAMODEL_API bool allowsScalingXf() const
    {
        return allowsScalingXfOverride_.value_or( allowsScalingXfByDefault_() );
    }
    DATAMODEL_API void setAllowsScalingXf( std::optional<bool> allow ) { allowsScalingXfOverride_ = allow; }
    DATAMODEL_API void resetAllowsScalingXf() { allowsScalingXfOverride_.reset(); }
protected:
    DATAMODEL_API DentalMeshObject();
    DentalMeshObject( DentalMeshObject&& ) noexcept = default;
    DentalMeshObject& operator=( DentalMeshObject&& ) noexcept = default;

    // this ctor is public only for std::make_shared used inside clone()
    DentalMeshObject( ProtectedStruct, const DentalMeshObject& obj ) : DentalMeshObject( obj ) {}
    DentalMeshObject( const DentalMeshObject& );

    virtual void swapBase_( MR::Object& ) override = 0;
    DATAMODEL_API virtual void serializeFields_( Json::Value& ) const override;
    // All DentalBitSets needs to be validated. So use deserializeFieldsDental_ instead of deserializeFields_
    DATAMODEL_API virtual void deserializeFields_( const Json::Value& ) override final;
    // deserializeFields_ with validation
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& );
    DATAMODEL_API virtual GeometryDataUpdater::ValidationResult validateDataForSerialize_() const;
    DATAMODEL_API virtual MR::Expected<std::future<MR::Expected<void>>> serializeModel_(
        const std::filesystem::path& path ) const override;

    DATAMODEL_API virtual MR::Expected<void> setSharedModel_( const Object& other ) override;
    DATAMODEL_API virtual bool sameModels( const Object& other ) const override;

    DATAMODEL_API virtual bool isNeedCloneDentalDataBeforeGeometryChanged_();

    // per-type default for allowsScalingXf(); override in subclasses that may carry a scaling xf
    DATAMODEL_API virtual bool allowsScalingXfByDefault_() const { return false; }

    DATAMODEL_API virtual void onMeshChanged() {}

    void setMesh_( std::shared_ptr<MR::Mesh>&& mesh );
    // after swapBase_ swapped the objects, gives the glow back to this one
    DATAMODEL_API void keepRuntimeHighlight_( DentalMeshObject& swappedWith );

    SculptingProtectedDentalMesh sculptingProtectedDentalMesh_;
private:
    DATAMODEL_API virtual void setupRenderObject_() const override;
    // call when change mesh signal spawn
    void onMeshChanged_();
    DATAMODEL_API MR::Expected<void> deserializeModel_(
        const std::filesystem::path& path, MR::ProgressCallback progressCb = {} ) override;

    DentalMaterials::DentalMaterial material_;
    std::optional<DentalMaterials::GlowParams> glow_;
    std::optional<MR::MeshTexture> envMap_;
    mutable bool dirtyEnvMap_ = true;

    // flag if mesh is changing and DentalData may be not valid
    bool geometryDirty_ = false;

    boost::signals2::scoped_connection meshChangedConnection_;

    /// next block of member used only in backup process (for autosaving)
    /// do not serialize this members!!!

    // true if model was changed after the latest backup
    bool needBackup_ = false;
    // if true there no need to backup model again after the latest backup (model is not changed)
    bool skipModelSerialization_ = false;
    // true if model is shared by multiple objects in backup
    bool modelIsShared_ = false;
    // save link to shared model when serialize object (empty if model is not shared)
    mutable std::string linkToModel_;
    // link to model saved in the latest backup for comparing paths to models in the latest backup and new backup (set
    // before new backup)
    std::string linkToBackupModel_;
    // set when changing xf
    bool xfChanging_ = false;

    // runtime-only override of allowsScalingXf() default; not serialized
    std::optional<bool> allowsScalingXfOverride_;
};

} // namespace DataModel
