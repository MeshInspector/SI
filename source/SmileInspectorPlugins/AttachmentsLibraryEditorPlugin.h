#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentCheck.h"
#include "DataModel/AttachmentShape.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AttachmentsLibraryEditorPlugin : public SmileListenerPlugin<MR::MouseDownListener>
{
public:
    AttachmentsLibraryEditorPlugin();
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual std::string disableReason_() const override;
    virtual bool shouldRunModalDialog_() override;

    virtual void drawDialogContent_( ImGuiContext* ) override;

    // What the json beside the mesh of a shape holds
    struct ShapeMeta
    {
        std::optional<DataModel::AttachmentBasis> basis;
        DataModel::VolumeModificationParams volumeModificationParams;
        DataModel::AttachmentCheckExceptions checkExceptions;
    };
    // A shape of the library open in the editor, as its files say
    struct LibraryShape
    {
        std::filesystem::path meshPath;
        std::string libraryName; // the folder of the shape, relative to the library folder
        std::string shapeName;
        ShapeMeta meta;
    };

    // The library: its folder, the temporary folder that holds it when it came from a zip, and its shapes
    std::filesystem::path libraryFolder_;
    std::optional<MR::UniqueTemporaryFolder> temporaryLibraryFolder_;
    std::string librarySource_; // what it was opened from, for the user
    std::vector<LibraryShape> libraryShapes_;
    // a shape of a temporary library was saved and the library not yet saved to a zip or a folder
    bool temporaryLibraryChanged_ = false;

    // The shape open for editing
    std::shared_ptr<MR::ObjectMesh> currentAttachment_;
    std::filesystem::path pathToAttachment_;
    bool centralPointIsOnFacet_ = true;
    std::optional<DataModel::AttachmentBasis> attachmentBasis_;
    DataModel::VolumeModificationParams volumeModificationParams_;
    DataModel::AttachmentCheckExceptions checkExceptions_;
    bool currentShapeChanged_ = false; // edited and not saved to its json
    // what the fields of the name and the folder of the open shape hold, applied by Rename / move
    std::string shapeNameInput_;
    std::string shapeFolderInput_;
    bool openChecksWindow_ = false;

    std::shared_ptr<MR::Object> basisGfx_;

    void drawLibraryButtons_();
    void onLibraryFolderPicked_( const std::filesystem::path& folder );
    void onLibraryZipPicked_( const std::filesystem::path& zipFile );
    void onAttachmentToAddPicked_( const std::filesystem::path& meshFile );
    void onSaveZipPicked_( const std::filesystem::path& zipFile );
    void onSaveFolderPicked_( const std::filesystem::path& folder );
    void drawLibraryPath_();
    void drawLibraryTable_();
    // What a click on a row of the library table asks for: its shape, or the checks window of its shape
    enum class RowClick
    {
        None,
        OpenShape,
        Checks
    };
    RowClick drawLibraryTableRow_( const LibraryShape& shape );
    void drawCurrentShape_();
    void drawShapeLocation_();
    void drawVolumeModifierChoice_();
    // the line of the default checks: how many apply, and the button of their window
    void drawDefaultChecks_();
    void drawChecksWindow_();

    // Runs @p action at once, or once the user agreed to lose the unsaved changes; @p leavesLibrary counts
    // the changes of a temporary library not saved to a zip or a folder as well
    void runAfterUnsavedChangesAnswered_( std::function<void()> action, bool leavesLibrary );
    // What would be lost, empty when nothing
    std::string unsavedChangesText_( bool leavesLibrary ) const;

    void openLibraryFolder_(
        const std::filesystem::path& folder, std::optional<MR::UniqueTemporaryFolder> temporaryFolder,
        const std::string& source );
    void openLibraryZip_( const std::filesystem::path& zipFile );
    void openDefaultLibrary_();
    void closeLibrary_();
    void rescanLibrary_();
    void addAttachmentToLibrary_( const std::filesystem::path& meshFile );
    // Where a new attachment goes: the folder of the open shape, else of the first shape, else a new one
    std::filesystem::path folderForNewAttachment_() const;
    void saveLibraryToZip_( const std::filesystem::path& zipFile );
    // A copy of the library laid out as the application reads a zip: its folders as they are, and the files of
    // its root in a folder of their own, named @p rootLibraryName
    bool stageLibraryForZip_( const std::filesystem::path& stagingFolder, const std::string& rootLibraryName ) const;
    void saveLibraryToFolder_( const std::filesystem::path& folder );

    static ShapeMeta readShapeMeta_( const std::filesystem::path& meshPath );
    // by value: reopening the open shape passes pathToAttachment_, which closing the shape clears
    void openShape_( std::filesystem::path meshPath );
    void closeShape_();
    void saveCurrentShape_();
    // Renames the open shape and moves it, its json with it, as the name and folder fields say
    void moveCurrentShape_();
    void askToDeleteCurrentShape_();
    // Deletes the mesh of the open shape and its json, and closes the shape
    void deleteCurrentShape_();
    // A folder left empty would stay in the library as a library without shapes: removed, with its empty parents
    void removeEmptyFolders_( const std::filesystem::path& folder ) const;
    // the folder of the open shape relative to the library, empty for its root
    std::string currentShapeFolder_() const;
    void resetShapeLocationInputs_();

    void updatePosition_( const MR::Mesh& mesh, const MR::Vector3f& pickPoint, const bool onFacet );
    void updateBasisGfx_();
    void removeBasisGfx_();

    void makeAttachmentObj_( std::shared_ptr<MR::Mesh> mesh );
};
