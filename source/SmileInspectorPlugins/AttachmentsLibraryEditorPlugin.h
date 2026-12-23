#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentCheck.h"
#include "DataModel/AttachmentShape.h"

class AttachmentsLibraryEditorPlugin : public SmileListenerPlugin<MR::MouseDownListener>
{
public:
    AttachmentsLibraryEditorPlugin();
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    virtual void drawDialogContent_( ImGuiContext* ) override;

    std::shared_ptr<MR::ObjectMesh> currentAttachment_;
    std::filesystem::path pathToAttachment_;
    bool centralPointIsOnFacet_ = true;

    std::optional<DataModel::AttachmentBasis> attachmentBasis_;
    DataModel::VolumeModificationParams volumeModificationParams_;
    DataModel::AttachmentCheckExceptions checkExceptions_;

    std::shared_ptr<MR::Object> basisGfx_;

    void updatePosition_( const MR::Mesh& mesh, const MR::Vector3f& pickPoint, const bool onFacet );
    void updateBasisGfx_();

    void makeAttachmentObj_( std::shared_ptr<MR::Mesh> mesh );
    void exportOrientation_();
    void drawVolumeModifierChoice_();
    void drawCheckExceptions_();
    // Reads the basis, the volume parameters and the checks from the json beside the mesh, whichever it holds
    void readShapeMeta_( const std::filesystem::path& meshPath );
};
