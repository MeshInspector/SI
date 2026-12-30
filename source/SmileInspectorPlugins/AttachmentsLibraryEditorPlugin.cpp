#include "AttachmentsLibraryEditorPlugin.h"

#include "SmileInspectorCommonPlugins/AttachmentChecksUI.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/LibrariesAttachmentsManager.h"
#include "DataModelUtils/RecognizeFiles.h"

#include "DataModel/DataModelUtils.h"

#include "Geometry/VectorUtils.h"

#include "Utils/LastFolderHelper.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRZip.h"
#include "MRSymbolMesh/MRObjectLabel.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"
#include "MRViewer/MRUITestEngine.h"

#include <algorithm>
#include <array>
#include <fstream>

constexpr const char* cLastFolderHintKey = "LastLoadedAttachmentsEditor";
constexpr const char* cNewLibraryFolderName = "NewLibrary";
constexpr int LIBRARY_TABLE_CHECKS_COLUMN = 4;

static MR::FaceBitSet getCodirectFBV( const MR::Mesh& mesh, const MR::Vector3f& dir, const float critDot )
{
    const MR::FaceBitSet& validFBV = mesh.topology.getValidFaces();
    MR::FaceBitSet codirectFBV( validFBV.size(), false );

    MR::BitSetParallelFor(
        validFBV,
        [&]( const MR::FaceId f )
        {
            if ( MR::dot( mesh.normal( f ), dir ) > critDot )
            {
                codirectFBV.set( f, true );
            }
        } );

    return codirectFBV;
}

// Typically touching region is a facet
static MR::FaceBitSet sDetectTouchingRegion(
    const MR::Mesh& attachment, const MR::Vector3f& toToothDir, const MR::FaceId pickedFace )
{
    const MR::FaceBitSet codirectFBV = getCodirectFBV( attachment, toToothDir, 0.99f );
    std::vector<MR::FaceBitSet> componentsFBV = MR::MeshComponents::getAllComponents( { attachment, &codirectFBV } );
    for ( auto& component : componentsFBV )
    {
        if ( component.test( pickedFace ) )
        {
            return std::move( component );
        }
    }

    return {};
}

static std::filesystem::path sShapeJsonPath( const std::filesystem::path& meshPath )
{
    std::filesystem::path jsonPath = meshPath;
    jsonPath.replace_extension( ".json" );
    return jsonPath;
}

static std::string sVolumeModificationName( const DataModel::Attachment::VolumeModificationType type )
{
    switch ( type )
    {
    case DataModel::Attachment::VolumeModificationType::VOLUME_ADD:
        return s_tr( "Additive" );
    case DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT:
        return s_tr( "Subtractive" );
    case DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION:
        return s_tr( "Nothing" );
    }
    MLHelpers::fatalError( "Attachments library editor: a volume modification without its name" );
}

static const char* sVolumeModificationSymbol( const DataModel::Attachment::VolumeModificationType type )
{
    switch ( type )
    {
    case DataModel::Attachment::VolumeModificationType::VOLUME_ADD:
        return "+";
    case DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT:
        return "-";
    case DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION:
        return "0";
    }
    MLHelpers::fatalError( "Attachments library editor: a volume modification without its symbol" );
}

static std::string sChecksSummary( const DataModel::AttachmentCheckExceptions& exceptions )
{
    const int appliedCount = AttachmentChecksUI::appliedCheckCount( exceptions );
    if ( appliedCount == 0 )
        return s_tr( "none" );
    if ( appliedCount == int( DataModel::cAttachmentChecks.size() ) )
        return s_tr( "all" );
    return fmt::format( f_tr( "{} of {}" ), appliedCount, DataModel::cAttachmentChecks.size() );
}

static std::string sChecksTooltip( const DataModel::AttachmentCheckExceptions& exceptions )
{
    if ( exceptions.noChecks() )
        return s_tr( "No checks for an attachment of this shape." );
    std::string switchedOff;
    for ( const DataModel::AttachmentCheck check : DataModel::cAttachmentChecks )
        if ( exceptions.isSwitchedOff( check ) )
            switchedOff += "\n- " + AttachmentChecksUI::checkLabel( check );
    if ( switchedOff.empty() )
        return s_tr( "Every check applies to an attachment of this shape." );
    return fmt::format( f_tr( "Switched off for an attachment of this shape:{}" ), switchedOff );
}

static void sTableHeader( const char* label, const char* tooltip )
{
    ImGui::TableNextColumn();
    ImGui::TableHeader( label );
    if ( tooltip )
        ImGuiHelpers::setEnabledTooltipIfHovered( tooltip );
}

// a name of a file alone: no folder in it, nothing the file system would read as one
static bool sIsPlainFileName( const std::string& name )
{
    const std::filesystem::path namePath = PathUtils::stringToPath( name );
    return !name.empty() && name != "." && name != ".." && namePath == namePath.filename() &&
        name.find_first_of( "/\\:*?\"<>|" ) == std::string::npos;
}

// a folder inside the library: relative, and never climbing out of it
static bool sIsFolderInsideLibrary( const std::string& folder )
{
    const std::filesystem::path folderPath = PathUtils::stringToPath( folder ).lexically_normal();
    if ( folderPath.has_root_path() || folder.find_first_of( ":*?\"<>|" ) != std::string::npos )
        return false;
    return std::ranges::none_of( folderPath, []( const std::filesystem::path& part ) { return part == ".."; } );
}

static MR::Vector2f sEqualButtonSize( const int buttonsInRow )
{
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    return { ( ImGui::GetContentRegionAvail().x - spacing * float( buttonsInRow - 1 ) ) / float( buttonsInRow ), 0.f };
}

static void sNotifyError( const std::string& text )
{
    Logs::error( "Attachments library editor: {}", text );
    MR::pushNotification( { .text = text, .type = MR::NotificationType::Error } );
}

// Moves the mesh of a shape and the json beside it, both or neither: a json that cannot follow brings the mesh back
static MR::Expected<void> sMoveShapeFiles( const std::filesystem::path& oldMesh, const std::filesystem::path& newMesh )
{
    const std::filesystem::path oldJson = sShapeJsonPath( oldMesh );
    const std::filesystem::path newJson = sShapeJsonPath( newMesh );
    std::error_code ec;
    // a change of the case of letters alone finds the same file on Windows: it is the file itself, not another
    const auto takenByAnother = [&ec]( const std::filesystem::path& destination, const std::filesystem::path& source )
    {
        return std::filesystem::exists( destination, ec ) && !std::filesystem::equivalent( destination, source, ec );
    };
    if ( takenByAnother( newMesh, oldMesh ) || takenByAnother( newJson, oldJson ) )
        return MR::unexpected(
            fmt::format( f_tr( "The library already has {}." ), PathUtils::pathToString( newMesh.filename() ) ) );
    const bool jsonExists = std::filesystem::exists( oldJson, ec );

    std::filesystem::create_directories( newMesh.parent_path(), ec );
    if ( !ec )
        std::filesystem::rename( oldMesh, newMesh, ec );
    if ( !ec && jsonExists )
    {
        std::filesystem::rename( oldJson, newJson, ec );
        std::error_code rollbackEc;
        if ( ec )
            std::filesystem::rename( newMesh, oldMesh, rollbackEc );
        if ( rollbackEc )
            return MR::unexpected(
                fmt::format(
                    f_tr( "{} is moved without its json, which stays as {}: {}" ), PathUtils::pathToString( newMesh ),
                    PathUtils::pathToString( oldJson ), MR::systemToUtf8( rollbackEc.message() ) ) );
    }
    if ( ec )
        return MR::unexpected(
            fmt::format(
                f_tr( "Cannot move {}: {}" ), PathUtils::pathToString( oldMesh.filename() ),
                MR::systemToUtf8( ec.message() ) ) );
    return {};
}

AttachmentsLibraryEditorPlugin::AttachmentsLibraryEditorPlugin() : PluginParent( "Attachments Library Editor Plugin" )
{}

bool AttachmentsLibraryEditorPlugin::onSmilePluginEnable_()
{
    assert( !attachmentBasis_.has_value() );
    assert( pathToAttachment_.empty() );

    // 99% time required default setting
    centralPointIsOnFacet_ = true;

    return true;
}

bool AttachmentsLibraryEditorPlugin::onSmilePluginDisable_()
{
    closeLibrary_();
    return true;
}

std::string AttachmentsLibraryEditorPlugin::disableReason_() const
{
    if ( DataModel::isCaseOpened() )
        return s_tr( "Close the case to edit attachment libraries." );
    return {};
}

bool AttachmentsLibraryEditorPlugin::shouldRunModalDialog_()
{
    if ( PluginParent::shouldRunModalDialog_() )
        return true;

    const std::string lostText = unsavedChangesText_( true );
    if ( lostText.empty() )
        return false;

    modalDialogData_ = {
        .dialogType = HelpersUI::ModalDialogType::YesNo,
        .name = s_tr( "Unsaved changes" ),
        .texts = { lostText, s_tr( "Close the editor and lose them?" ) },
        // the editor closes only once nothing is left to ask about
        .okYesCallback =
            [this]
        {
            currentShapeChanged_ = false;
            temporaryLibraryChanged_ = false;
        },
        .yesButtonName = s_tr( "Close anyway" ),
        .noButtonName = s_tr( "Stay" ),
    };
    return true;
}

bool AttachmentsLibraryEditorPlugin::onMouseDown_( MR::MouseButton btn, [[maybe_unused]] int modifiers )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }

    MR::Viewport& viewport = MR::getViewerInstance().viewport();
    auto [obj, pick] = viewport.pick_render_object();
    if ( obj == currentAttachment_ )
    {
        updatePosition_( *currentAttachment_->meshPtr(), pick.point, centralPointIsOnFacet_ );
        updateBasisGfx_();
        currentShapeChanged_ = true;
        return true;
    }

    return false;
}

void AttachmentsLibraryEditorPlugin::drawDialogContent_( ImGuiContext* )
{
    drawLibraryButtons_();
    if ( !libraryFolder_.empty() )
        drawLibraryTable_();
    if ( currentAttachment_ )
        drawCurrentShape_();
}

void AttachmentsLibraryEditorPlugin::drawLibraryButtons_()
{
    const std::filesystem::path lastFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );
    MR::FileParameters zipParams{ .baseFolder = lastFolder };
    zipParams.filters.push_back( { _tr( "ZIP File" ), "*.zip" } );

    SI::UI::sectionHeaderInline( _tr( "Load library" ) );
    const MR::Vector2f thirdWidth = sEqualButtonSize( 3 );
    ImGui::PushID( "Load" );
    if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Folder" ), thirdWidth ) )
        MR::openFolderDialogAsync(
            [this]( const std::filesystem::path& folder ) { onLibraryFolderPicked_( folder ); }, lastFolder );
    ImGui::SameLine();
    if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Zip" ), thirdWidth ) )
        MR::openFileDialogAsync(
            [this]( const std::filesystem::path& zipFile ) { onLibraryZipPicked_( zipFile ); }, zipParams );
    ImGui::SameLine();
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, _tr( "Default" ), thirdWidth,
             _tr( "The library the application uses by default." ) ) )
        runAfterUnsavedChangesAnswered_( [this] { openDefaultLibrary_(); }, true );
    ImGui::PopID();

    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, _tr( "Add attachment to library" ), sEqualButtonSize( 1 ),
             _tr( "Copies the mesh, and the json beside it if there is one, into the library. Without a library "
                  "open, a new one is started in a temporary folder." ) ) )
        MR::openFileDialogAsync(
            [this]( const std::filesystem::path& meshFile ) { onAttachmentToAddPicked_( meshFile ); },
            { .baseFolder = lastFolder } );

    const bool libraryOpen = !libraryFolder_.empty();
    if ( !libraryOpen )
        return;

    SI::UI::sectionHeader( _tr( "Save library" ) );
    const MR::Vector2f halfWidth = sEqualButtonSize( 2 );
    ImGui::PushID( "Save" );
    if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Zip" ), halfWidth ) )
        MR::saveFileDialogAsync(
            [this]( const std::filesystem::path& zipFile ) { onSaveZipPicked_( zipFile ); }, zipParams );
    ImGui::SameLine();
    const bool libraryIsTemporary = temporaryLibraryFolder_.has_value();
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, _tr( "Folder" ), halfWidth,
             _tr( "Copies the library into an empty folder and goes on editing it there." ),
             libraryIsTemporary ? nullptr : _tr( "The library is edited in its own folder already." ) ) )
        MR::openFolderDialogAsync(
            [this]( const std::filesystem::path& folder ) { onSaveFolderPicked_( folder ); }, lastFolder );
    ImGui::PopID();

    drawLibraryPath_();
    if ( libraryIsTemporary )
        SI::UI::hintText(
            _tr( "The library is in a temporary folder: save it to a zip or a folder to keep the changes." ) );
}

void AttachmentsLibraryEditorPlugin::onLibraryFolderPicked_( const std::filesystem::path& folder )
{
    if ( folder.empty() )
        return;
    runAfterUnsavedChangesAnswered_(
        [this, folder]
        {
            LastFolderHelper::setLastFolder( cLastFolderHintKey, folder );
            openLibraryFolder_( folder, std::nullopt, PathUtils::pathToString( folder ) );
        },
        true );
}

void AttachmentsLibraryEditorPlugin::onLibraryZipPicked_( const std::filesystem::path& zipFile )
{
    if ( zipFile.empty() )
        return;
    runAfterUnsavedChangesAnswered_(
        [this, zipFile]
        {
            LastFolderHelper::setLastFolder( cLastFolderHintKey, zipFile.parent_path() );
            openLibraryZip_( zipFile );
        },
        true );
}

void AttachmentsLibraryEditorPlugin::onAttachmentToAddPicked_( const std::filesystem::path& meshFile )
{
    if ( meshFile.empty() )
        return;
    runAfterUnsavedChangesAnswered_(
        [this, meshFile]
        {
            LastFolderHelper::setLastFolder( cLastFolderHintKey, meshFile.parent_path() );
            addAttachmentToLibrary_( meshFile );
        },
        false );
}

void AttachmentsLibraryEditorPlugin::onSaveZipPicked_( const std::filesystem::path& zipFile )
{
    if ( !zipFile.empty() )
        runAfterUnsavedChangesAnswered_( [this, zipFile] { saveLibraryToZip_( zipFile ); }, false );
}

void AttachmentsLibraryEditorPlugin::onSaveFolderPicked_( const std::filesystem::path& folder )
{
    if ( !folder.empty() )
        runAfterUnsavedChangesAnswered_( [this, folder] { saveLibraryToFolder_( folder ); }, false );
}

void AttachmentsLibraryEditorPlugin::drawLibraryPath_()
{
    const float copyButtonSize = ImGui::GetFrameHeight();
    ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - copyButtonSize - ImGui::GetStyle().ItemSpacing.x );
    SI::UI::inputTextReadOnly( "##LibraryPath", librarySource_ );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "What the library was opened from." ) );
    ImGui::SameLine();
    HelpersUI::WithStyle iconButtonStyle( "FlatIconButton" );
    if ( ImGuiHelpers::buttonIconicSvg(
             SI::UI::cCopyIcon, { copyButtonSize, copyButtonSize }, "##CopyLibraryPath",
             { copyButtonSize, copyButtonSize }, _tr( "Copy the path of the library" ) ) )
        ImGui::SetClipboardText( librarySource_.c_str() );
}

void AttachmentsLibraryEditorPlugin::drawLibraryTable_()
{
    if ( libraryShapes_.empty() )
    {
        SI::UI::hintText( _tr( "No attachment meshes in the library yet." ) );
        return;
    }

    constexpr ImGuiTableFlags cTableFlags =
        ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
    const ImVec2 tableSize{ 0.f, 220.f * MR::UI::scale() };
    std::optional<std::filesystem::path> clickedMesh;
    bool checksClicked = false;
    {
        HelpersUI::WithStyle tableStyle( SI::UI::cDialogTableStyle );
        const float headerHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.f;
        if ( !SI::UI::beginDialogTable( "##AttachmentsLibraryTable", 5, cTableFlags, tableSize, headerHeight ) )
            return;

        ImGui::TableSetupScrollFreeze( 0, 1 );
        ImGui::TableSetupColumn( "##Folder", ImGuiTableColumnFlags_WidthStretch, 1.f );
        ImGui::TableSetupColumn( "##Shape", ImGuiTableColumnFlags_WidthStretch, 2.5f );
        ImGui::TableSetupColumn( "##Basis", ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( "##Volume", ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( "##Checks", ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableNextRow( ImGuiTableRowFlags_Headers );
        sTableHeader( _tr( "Folder" ), nullptr );
        sTableHeader( _tr( "Shape" ), nullptr );
        sTableHeader( _tr( "B" ), _tr( "Basis: + the shape has one, - it is placed as its mesh stands." ) );
        sTableHeader( _tr( "V" ), _tr( "Volume modification: + additive, - subtractive, 0 nothing." ) );
        sTableHeader(
            _tr( "Chk" ),
            _tr( "Default checks: how many of them apply. The icon is orange when some are switched off, and "
                 "crossed out when the shape takes no checks." ) );
        for ( const LibraryShape& shape : libraryShapes_ )
        {
            const RowClick click = drawLibraryTableRow_( shape );
            if ( click == RowClick::None )
                continue;
            clickedMesh = shape.meshPath;
            checksClicked = click == RowClick::Checks;
        }
        SI::UI::endDialogTable();
    }

    // opened after the table: the question of unsaved changes is a modal of its own
    if ( clickedMesh && *clickedMesh == pathToAttachment_ )
        openChecksWindow_ = checksClicked;
    else if ( clickedMesh )
        runAfterUnsavedChangesAnswered_(
            [this, meshPath = *clickedMesh, checksClicked]
            {
                openShape_( meshPath );
                openChecksWindow_ = checksClicked;
            },
            false );
}

AttachmentsLibraryEditorPlugin::RowClick AttachmentsLibraryEditorPlugin::drawLibraryTableRow_(
    const LibraryShape& shape )
{
    const std::string shapePath = PathUtils::pathToString( shape.meshPath );
    ImGui::PushID( shapePath.c_str() );
    // the test engine ignores PushID, and every shape of a library has the same label in the row
    const MR::UI::TestEngine::TreeGuard rowGroup( shapePath );
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const bool isOpen = shape.meshPath == pathToAttachment_;
    const std::string folderLabel = shape.libraryName.empty() ? std::string( "-" ) : shape.libraryName;
    const bool rowClicked =
        ImGuiHelpers::selectable( folderLabel.c_str(), isOpen, ImGuiSelectableFlags_SpanAllColumns );
    // the selectable spans the row, so the column under the mouse tells a click on the checks apart
    const bool checksClicked = rowClicked && ImGui::TableGetHoveredColumn() == LIBRARY_TABLE_CHECKS_COLUMN;
    ImGui::TableNextColumn();
    ImGuiHelpers::tableCellText( shape.shapeName + ( isOpen && currentShapeChanged_ ? " *" : "" ) );
    ImGui::TableNextColumn();
    // the open shape shows what is edited, saved or not
    const bool basisPresent = isOpen ? attachmentBasis_.has_value() : shape.meta.basis.has_value();
    const DataModel::Attachment::VolumeModificationType volumeType = isOpen
        ? volumeModificationParams_.defaultVolumeModificationType
        : shape.meta.volumeModificationParams.defaultVolumeModificationType;
    const DataModel::AttachmentCheckExceptions& exceptions = isOpen ? checkExceptions_ : shape.meta.checkExceptions;
    ImGuiHelpers::tableCellText( basisPresent ? "+" : "-" );
    ImGui::TableNextColumn();
    ImGuiHelpers::tableCellText( sVolumeModificationSymbol( volumeType ) );
    ImGui::TableNextColumn();
    if ( AttachmentChecksUI::drawChecksIconWithCount( exceptions, ImGui::GetTextLineHeight() ) )
        ImGuiHelpers::tooltipAtCursor( sChecksTooltip( exceptions ).c_str() );
    ImGui::PopID();
    if ( checksClicked )
        return RowClick::Checks;
    return rowClicked && !isOpen ? RowClick::OpenShape : RowClick::None;
}

void AttachmentsLibraryEditorPlugin::drawCurrentShape_()
{
    SI::UI::sectionHeader(
        fmt::format( f_tr( "Attachment: {}" ), PathUtils::pathToString( pathToAttachment_.stem() ) ) );
    drawShapeLocation_();

    ImGui::Text( "%s", _tr( "Click on tooth touching facet." ) );
    if ( SI::UI::checkbox( _tr( "Point on Facet" ), &centralPointIsOnFacet_ ) && attachmentBasis_.has_value() )
    {
        updatePosition_( *currentAttachment_->meshPtr(), attachmentBasis_.value().point, centralPointIsOnFacet_ );
        updateBasisGfx_();
        currentShapeChanged_ = true;
    }
    if ( !attachmentBasis_.has_value() )
        SI::UI::hintText( _tr( "No basis yet: the shape is placed as its mesh stands." ) );
    else if ( SI::UI::button( SI::UI::ButtonType::Secondary, _tr( "Rotate 45 degrees" ), { 0.f, 0.f } ) )
    {
        DataModel::AttachmentBasis& basis = attachmentBasis_.value();
        basis.upDir = MR::Matrix3f::rotation( basis.toothDir, MR::PI_F / 4.f ) * basis.upDir;
        updateBasisGfx_();
        currentShapeChanged_ = true;
    }

    drawVolumeModifierChoice_();
    drawDefaultChecks_();
    drawChecksWindow_();
    SI::UI::separator();

    const std::string unchangedReason = s_tr( "Nothing changed since the shape was saved." );
    const char* const disableReason = currentShapeChanged_ ? nullptr : unchangedReason.c_str();
    if ( SI::UI::button( SI::UI::ButtonType::Main, _tr( "Save" ), { 0.f, 0.f }, nullptr, disableReason ) )
        saveCurrentShape_();
    ImGui::SameLine();
    if ( SI::UI::button( SI::UI::ButtonType::Destructive, _tr( "Revert" ), { 0.f, 0.f }, nullptr, disableReason ) )
        openShape_( pathToAttachment_ );
}

void AttachmentsLibraryEditorPlugin::drawShapeLocation_()
{
    SI::UI::inputText( ( s_tr( "Name" ) + "##ShapeName" ).c_str(), shapeNameInput_ );
    SI::UI::inputText( ( s_tr( "Folder" ) + "##ShapeFolder" ).c_str(), shapeFolderInput_ );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "The folder of the shape inside the library, a library of its own in the application; a new one is "
             "made. Empty for the root of the library, which a zip keeps in a folder named after it." ) );

    const bool moved = shapeNameInput_ != PathUtils::pathToString( pathToAttachment_.stem() ) ||
        PathUtils::stringToPath( shapeFolderInput_ ).lexically_normal() !=
            PathUtils::stringToPath( currentShapeFolder_() ).lexically_normal();
    std::string disableReason;
    if ( !moved )
        disableReason = s_tr( "Type another name or folder first." );
    else if ( !sIsPlainFileName( shapeNameInput_ ) )
        disableReason = s_tr( "The name is empty or holds a character a file name cannot." );
    else if ( !sIsFolderInsideLibrary( shapeFolderInput_ ) )
        disableReason = s_tr( "The folder must lie inside the library." );
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, _tr( "Rename / move" ), { 0.f, 0.f },
             _tr( "Renames the mesh and its json, and moves them to the folder above." ), disableReason.c_str() ) )
        moveCurrentShape_();
    ImGui::SameLine();
    if ( SI::UI::button(
             SI::UI::ButtonType::Destructive, _tr( "Delete" ), { 0.f, 0.f },
             _tr( "Deletes the shape from the library: its mesh and its json." ) ) )
        askToDeleteCurrentShape_();
}

void AttachmentsLibraryEditorPlugin::askToDeleteCurrentShape_()
{
    const std::string shapeName = PathUtils::pathToString( pathToAttachment_.stem() );
    const std::string whereText = temporaryLibraryFolder_
        ? s_tr( "The library is in a temporary folder: the shape is gone from it once it is saved." )
        : s_tr( "The library is edited in its own folder: the files are deleted from the disk for good." );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( "Delete the shape" ),
          .texts = { fmt::format( f_tr( "Delete {} from the library?" ), shapeName ), whereText },
          .okYesCallback = [this] { deleteCurrentShape_(); },
          .yesButtonName = s_tr( "Delete" ),
          .noButtonName = s_tr( "Cancel" ) } );
}

void AttachmentsLibraryEditorPlugin::drawDefaultChecks_()
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted( fmt::format( f_tr( "Default checks: {}" ), sChecksSummary( checkExceptions_ ) ).c_str() );
    ImGuiHelpers::setEnabledTooltipIfHovered( sChecksTooltip( checkExceptions_ ).c_str() );
    ImGui::SameLine();
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, _tr( "Set up" ), { 0.f, 0.f },
             _tr( "Which checks an attachment of this shape starts with when it is placed." ) ) )
        openChecksWindow_ = true;
}

void AttachmentsLibraryEditorPlugin::drawChecksWindow_()
{
    constexpr char cPopupId[] = "##ShapeChecksWindow";
    if ( openChecksWindow_ )
    {
        ImGui::OpenPopup( cPopupId );
        openChecksWindow_ = false;
    }
    const std::string title =
        fmt::format( f_tr( "Default checks of the shape {}" ), PathUtils::pathToString( pathToAttachment_.stem() ) );
    const std::string shapeFolder = currentShapeFolder_();
    const std::string subtitle = fmt::format( f_tr( "Folder: {}" ), shapeFolder.empty() ? "-" : shapeFolder );
    if ( !AttachmentChecksUI::beginChecksWindow(
             cPopupId, title,
             _tr( "The checks an attachment of this shape starts with when it is placed; Place Attachments can "
                  "change them for each attachment. A check runs only when it is also switched on in the Checks tab "
                  "of Place Attachments." ),
             subtitle ) )
        return;
    if ( AttachmentChecksUI::drawCheckExceptions( checkExceptions_, _tr( "No checks for this shape" ) ) )
        currentShapeChanged_ = true;
    AttachmentChecksUI::endChecksWindow();
}

std::string AttachmentsLibraryEditorPlugin::unsavedChangesText_( const bool leavesLibrary ) const
{
    std::string text;
    if ( currentShapeChanged_ )
        text = fmt::format(
            f_tr( "The changes of the attachment {} are not saved." ),
            PathUtils::pathToString( pathToAttachment_.stem() ) );
    if ( leavesLibrary && temporaryLibraryFolder_ && temporaryLibraryChanged_ )
    {
        if ( !text.empty() )
            text += "\n";
        text += s_tr( "The library is in a temporary folder, and its changes are not saved to a zip or a folder." );
    }
    return text;
}

void AttachmentsLibraryEditorPlugin::runAfterUnsavedChangesAnswered_(
    std::function<void()> action, const bool leavesLibrary )
{
    const std::string lostText = unsavedChangesText_( leavesLibrary );
    if ( lostText.empty() )
    {
        action();
        return;
    }
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( "Unsaved changes" ),
          .texts = { lostText, s_tr( "Go on and lose them?" ) },
          .okYesCallback = std::move( action ),
          .yesButtonName = s_tr( "Lose them" ),
          .noButtonName = s_tr( "Stay" ) } );
}

void AttachmentsLibraryEditorPlugin::openLibraryFolder_(
    const std::filesystem::path& folder, std::optional<MR::UniqueTemporaryFolder> temporaryFolder,
    const std::string& source )
{
    closeLibrary_();
    libraryFolder_ = folder;
    temporaryLibraryFolder_ = std::move( temporaryFolder );
    librarySource_ = source;
    rescanLibrary_();
    Logs::info(
        "Attachments library editor: opened {} ({} shapes{})", source, libraryShapes_.size(),
        temporaryLibraryFolder_ ? ", in a temporary folder" : "" );
}

void AttachmentsLibraryEditorPlugin::openLibraryZip_( const std::filesystem::path& zipFile )
{
    MR::UniqueTemporaryFolder temporaryFolder;
    if ( !temporaryFolder )
    {
        sNotifyError( s_tr( "Cannot create a temporary folder." ) );
        return;
    }
    if ( const auto unpacked = MR::decompressZip( zipFile, temporaryFolder ); !unpacked )
    {
        sNotifyError(
            fmt::format( f_tr( "Cannot unpack {}: {}" ), PathUtils::pathToString( zipFile ), unpacked.error() ) );
        return;
    }
    const std::filesystem::path folder = temporaryFolder;
    openLibraryFolder_( folder, std::move( temporaryFolder ), PathUtils::pathToString( zipFile ) );
}

void AttachmentsLibraryEditorPlugin::openDefaultLibrary_()
{
    // attachments are placed on orthodontic cases, whose default library the configuration names
    constexpr Utils::CaseType cCaseType = Utils::CaseType::Orthodontical;
    const Libraries::LibrariesAttachments& libraries = Libraries::LibrariesAttachments::instance();
    const std::string defaultName = libraries.defaultLibraryName( cCaseType );
    for ( const Libraries::LibraryFileInfo& file : libraries.getAvailableLibrariesForCaseType( cCaseType ) )
    {
        if ( file.name == defaultName )
        {
            openLibraryZip_( file.path );
            return;
        }
    }
    sNotifyError( fmt::format( f_tr( "The default attachments library {} is not available." ), defaultName ) );
}

void AttachmentsLibraryEditorPlugin::closeLibrary_()
{
    closeShape_();
    libraryShapes_.clear();
    librarySource_.clear();
    libraryFolder_.clear();
    temporaryLibraryFolder_.reset();
    temporaryLibraryChanged_ = false;
}

void AttachmentsLibraryEditorPlugin::rescanLibrary_()
{
    libraryShapes_.clear();
    std::error_code ec;
    for ( auto it = std::filesystem::recursive_directory_iterator( libraryFolder_, ec );
          !ec && it != std::filesystem::recursive_directory_iterator(); it.increment( ec ) )
    {
        if ( !it->is_regular_file( ec ) || !recognizeFileType( it->path() ) )
            continue;
        const std::filesystem::path relativeFolder = it->path().parent_path().lexically_relative( libraryFolder_ );
        libraryShapes_.push_back(
            { .meshPath = it->path(),
              .libraryName = relativeFolder == "." ? std::string() : PathUtils::pathToString( relativeFolder ),
              .shapeName = PathUtils::pathToString( it->path().stem() ),
              .meta = readShapeMeta_( it->path() ) } );
    }
    if ( ec )
        Logs::warn(
            "Attachments library editor: {} is not read through: {}", PathUtils::pathToString( libraryFolder_ ),
            MR::systemToUtf8( ec.message() ) );
    std::ranges::sort(
        libraryShapes_, {},
        []( const LibraryShape& shape ) { return std::tie( shape.libraryName, shape.shapeName ); } );
}

std::filesystem::path AttachmentsLibraryEditorPlugin::folderForNewAttachment_() const
{
    if ( !pathToAttachment_.empty() )
        return pathToAttachment_.parent_path();
    if ( !libraryShapes_.empty() )
        return libraryShapes_.front().meshPath.parent_path();
    // the application reads a zip as a folder per library, so a new temporary library gets one
    if ( temporaryLibraryFolder_ )
        return libraryFolder_ / cNewLibraryFolderName;
    return libraryFolder_;
}

void AttachmentsLibraryEditorPlugin::addAttachmentToLibrary_( const std::filesystem::path& meshFile )
{
    if ( !recognizeFileType( meshFile ) )
    {
        sNotifyError( fmt::format( f_tr( "{} is not a mesh." ), PathUtils::pathToString( meshFile.filename() ) ) );
        return;
    }
    if ( libraryFolder_.empty() )
    {
        MR::UniqueTemporaryFolder temporaryFolder;
        if ( !temporaryFolder )
        {
            sNotifyError( s_tr( "Cannot create a temporary folder." ) );
            return;
        }
        const std::filesystem::path folder = temporaryFolder;
        openLibraryFolder_( folder, std::move( temporaryFolder ), s_tr( "New library" ) );
    }

    const std::filesystem::path destinationFolder = folderForNewAttachment_();
    const std::filesystem::path destinationMesh = destinationFolder / meshFile.filename();
    std::error_code ec;
    if ( std::filesystem::exists( destinationMesh, ec ) )
    {
        sNotifyError(
            fmt::format( f_tr( "The library already has {}." ), PathUtils::pathToString( meshFile.filename() ) ) );
        return;
    }
    std::filesystem::create_directories( destinationFolder, ec );
    if ( !ec )
        std::filesystem::copy_file( meshFile, destinationMesh, ec );
    const std::filesystem::path sourceJson = sShapeJsonPath( meshFile );
    if ( !ec && std::filesystem::exists( sourceJson, ec ) )
        std::filesystem::copy_file( sourceJson, sShapeJsonPath( destinationMesh ), ec );
    if ( ec )
    {
        sNotifyError(
            fmt::format(
                f_tr( "Cannot copy {} into the library: {}" ), PathUtils::pathToString( meshFile.filename() ),
                MR::systemToUtf8( ec.message() ) ) );
        return;
    }

    Logs::info(
        "Attachments library editor: {} added to {}", PathUtils::pathToString( meshFile ),
        PathUtils::pathToString( destinationFolder ) );
    if ( temporaryLibraryFolder_ )
        temporaryLibraryChanged_ = true;
    rescanLibrary_();
    openShape_( destinationMesh );
}

void AttachmentsLibraryEditorPlugin::saveLibraryToZip_( const std::filesystem::path& zipFile )
{
    // the application reads a zip as a folder per library: shapes lying in the root of the library get one
    const bool shapesInRoot =
        std::ranges::any_of( libraryShapes_, []( const LibraryShape& shape ) { return shape.libraryName.empty(); } );
    std::optional<MR::UniqueTemporaryFolder> stagingFolder;
    std::filesystem::path zippedFolder = libraryFolder_;
    if ( shapesInRoot )
    {
        stagingFolder.emplace();
        if ( !*stagingFolder )
        {
            sNotifyError( s_tr( "Cannot create a temporary folder." ) );
            return;
        }
        if ( !stageLibraryForZip_( *stagingFolder, PathUtils::pathToString( zipFile.stem() ) ) )
            return;
        zippedFolder = *stagingFolder;
    }

    if ( const auto compressed = MR::compressZip( zipFile, zippedFolder ); !compressed )
    {
        sNotifyError(
            fmt::format( f_tr( "Cannot write {}: {}" ), PathUtils::pathToString( zipFile ), compressed.error() ) );
        return;
    }
    temporaryLibraryChanged_ = false;
    Logs::info( "Attachments library editor: saved to {}", PathUtils::pathToString( zipFile ) );
    MR::pushNotification(
        { .text = fmt::format( f_tr( "The library is saved to {}" ), PathUtils::pathToString( zipFile ) ),
          .type = MR::NotificationType::Info } );
}

bool AttachmentsLibraryEditorPlugin::stageLibraryForZip_(
    const std::filesystem::path& stagingFolder, const std::string& rootLibraryName ) const
{
    std::error_code ec;
    const std::filesystem::path rootLibraryFolder = stagingFolder / PathUtils::stringToPath( rootLibraryName );
    std::filesystem::create_directories( rootLibraryFolder, ec );
    for ( auto it = std::filesystem::directory_iterator( libraryFolder_, ec );
          !ec && it != std::filesystem::directory_iterator(); it.increment( ec ) )
    {
        const bool isFolder = it->is_directory( ec );
        const std::filesystem::path target = ( isFolder ? stagingFolder : rootLibraryFolder ) / it->path().filename();
        if ( !ec )
            std::filesystem::copy( it->path(), target, std::filesystem::copy_options::recursive, ec );
        if ( ec )
            break;
    }
    if ( ec )
        sNotifyError( fmt::format( f_tr( "Cannot prepare the zip: {}" ), MR::systemToUtf8( ec.message() ) ) );
    return !ec;
}

void AttachmentsLibraryEditorPlugin::saveLibraryToFolder_( const std::filesystem::path& folder )
{
    std::error_code ec;
    if ( !std::filesystem::is_empty( folder, ec ) || ec )
    {
        sNotifyError( s_tr( "Pick an empty folder: the library is copied into it." ) );
        return;
    }
    std::filesystem::copy( libraryFolder_, folder, std::filesystem::copy_options::recursive, ec );
    if ( ec )
    {
        sNotifyError(
            fmt::format(
                f_tr( "Cannot copy the library into {}: {}" ), PathUtils::pathToString( folder ),
                MR::systemToUtf8( ec.message() ) ) );
        return;
    }

    const std::filesystem::path openShapeRelative =
        pathToAttachment_.empty() ? std::filesystem::path() : pathToAttachment_.lexically_relative( libraryFolder_ );
    LastFolderHelper::setLastFolder( cLastFolderHintKey, folder );
    Logs::info(
        "Attachments library editor: the temporary library is copied to {}", PathUtils::pathToString( folder ) );
    openLibraryFolder_( folder, std::nullopt, PathUtils::pathToString( folder ) );
    if ( !openShapeRelative.empty() )
        openShape_( folder / openShapeRelative );
}

AttachmentsLibraryEditorPlugin::ShapeMeta AttachmentsLibraryEditorPlugin::readShapeMeta_(
    const std::filesystem::path& meshPath )
{
    ShapeMeta meta;
    const std::filesystem::path jsonPath = sShapeJsonPath( meshPath );
    std::error_code ec;
    if ( !std::filesystem::exists( jsonPath, ec ) )
        return meta;

    const auto root = MR::deserializeJsonValue( jsonPath );
    if ( !root || !root->isObject() )
    {
        Logs::warn(
            "Attachments library editor: {} is not read: {}", PathUtils::pathToString( jsonPath ),
            root ? std::string( "not an object" ) : root.error() );
        return meta;
    }
    // the reflection throws on a field it cannot read: one bad shape must not end the application
#ifndef __EMSCRIPTEN__
    try
#endif
    {
        if ( root->isMember( ATTACHMENT_BASIS ) )
            meta.basis =
                MLHelpers::JsonReflection::deserializeObject<DataModel::AttachmentBasis>( ( *root )[ATTACHMENT_BASIS] );
        if ( root->isMember( VOLUME_MODIFICATION_PARAMS ) )
            MLHelpers::JsonReflection::deserializeObject(
                meta.volumeModificationParams, ( *root )[VOLUME_MODIFICATION_PARAMS] );
    }
#ifndef __EMSCRIPTEN__
    catch ( const std::exception& e )
    {
        Logs::warn(
            "Attachments library editor: the basis or the volume of {} is not read: {}",
            PathUtils::pathToString( jsonPath ), e.what() );
        meta.basis.reset();
        meta.volumeModificationParams = {};
    }
#endif
    meta.checkExceptions = DataModel::AttachmentCheckExceptions::fromJson( *root, PathUtils::pathToString( jsonPath ) );
    return meta;
}

void AttachmentsLibraryEditorPlugin::openShape_( std::filesystem::path meshPath )
{
    auto loadedMesh = MR::MeshLoad::fromAnySupportedFormat( meshPath );
    if ( !loadedMesh )
    {
        sNotifyError(
            fmt::format( f_tr( "Cannot load {}: {}" ), PathUtils::pathToString( meshPath ), loadedMesh.error() ) );
        return;
    }
    closeShape_();
    makeAttachmentObj_( std::make_shared<MR::Mesh>( std::move( *loadedMesh ) ) );
    pathToAttachment_ = meshPath;
    resetShapeLocationInputs_();
    MR::getViewerInstance().preciseFitDataViewport( MR::ViewportMask::all(), MR::FitDataParams( 0.8f ) );

    // Typical default
    centralPointIsOnFacet_ = true;

    const ShapeMeta meta = readShapeMeta_( meshPath );
    attachmentBasis_ = meta.basis;
    volumeModificationParams_ = meta.volumeModificationParams;
    checkExceptions_ = meta.checkExceptions;
    if ( attachmentBasis_ )
        updateBasisGfx_();
    currentShapeChanged_ = false;
}

void AttachmentsLibraryEditorPlugin::closeShape_()
{
    removeBasisGfx_();
    if ( currentAttachment_ )
    {
        currentAttachment_->detachFromParent();
        currentAttachment_.reset();
    }
    pathToAttachment_.clear();
    attachmentBasis_.reset();
    volumeModificationParams_ = {};
    checkExceptions_ = {};
    currentShapeChanged_ = false;
}

void AttachmentsLibraryEditorPlugin::saveCurrentShape_()
{
    const std::filesystem::path jsonPath = sShapeJsonPath( pathToAttachment_ );

    // the shape may carry fields of its own beside what the editor sets
    Json::Value root( Json::objectValue );
    std::error_code ec;
    if ( std::filesystem::exists( jsonPath, ec ) )
    {
        auto existingRoot = MR::deserializeJsonValue( jsonPath );
        if ( existingRoot && existingRoot->isObject() )
            root = std::move( *existingRoot );
        else
            Logs::warn( "Attachment shape json {} is not read, written anew", PathUtils::pathToString( jsonPath ) );
    }
    if ( attachmentBasis_ )
        root[ATTACHMENT_BASIS] = MLHelpers::JsonReflection::serializeObject( *attachmentBasis_ );
    root[VOLUME_MODIFICATION_PARAMS] = MLHelpers::JsonReflection::serializeObject( volumeModificationParams_ );
    checkExceptions_.writeInto( root );

    std::ofstream out( jsonPath );
    out << root;
    out.close();
    if ( !out )
    {
        sNotifyError( fmt::format( f_tr( "Cannot write {}" ), PathUtils::pathToString( jsonPath ) ) );
        return;
    }

    Logs::info( "Attachments library editor: saved {}", PathUtils::pathToString( jsonPath ) );
    currentShapeChanged_ = false;
    if ( temporaryLibraryFolder_ )
        temporaryLibraryChanged_ = true;
    const auto savedShape = std::ranges::find( libraryShapes_, pathToAttachment_, &LibraryShape::meshPath );
    if ( savedShape != libraryShapes_.end() )
        savedShape->meta = { attachmentBasis_, volumeModificationParams_, checkExceptions_ };
}

void AttachmentsLibraryEditorPlugin::moveCurrentShape_()
{
    const std::filesystem::path oldMesh = pathToAttachment_;
    const std::filesystem::path oldFolder = oldMesh.parent_path();
    const std::filesystem::path newFolder =
        ( libraryFolder_ / PathUtils::stringToPath( shapeFolderInput_ ) ).lexically_normal();
    const std::filesystem::path newMesh =
        newFolder / ( PathUtils::stringToPath( shapeNameInput_ ).native() + oldMesh.extension().native() );
    const auto moved = sMoveShapeFiles( oldMesh, newMesh );
    std::error_code ec;
    if ( !moved )
    {
        sNotifyError( moved.error() );
        // the mesh stays where it went when the way back failed
        if ( !std::filesystem::exists( oldMesh, ec ) && std::filesystem::exists( newMesh, ec ) )
        {
            pathToAttachment_ = newMesh;
            resetShapeLocationInputs_();
        }
        rescanLibrary_();
        return;
    }

    removeEmptyFolders_( oldFolder );

    Logs::info(
        "Attachments library editor: {} moved to {}", PathUtils::pathToString( oldMesh ),
        PathUtils::pathToString( newMesh ) );
    pathToAttachment_ = newMesh;
    resetShapeLocationInputs_();
    if ( temporaryLibraryFolder_ )
        temporaryLibraryChanged_ = true;
    rescanLibrary_();
}

void AttachmentsLibraryEditorPlugin::deleteCurrentShape_()
{
    const std::filesystem::path meshPath = pathToAttachment_;
    std::error_code ec;
    std::filesystem::remove( meshPath, ec );
    if ( !ec )
        std::filesystem::remove( sShapeJsonPath( meshPath ), ec );
    if ( ec )
    {
        sNotifyError(
            fmt::format(
                f_tr( "Cannot delete {}: {}" ), PathUtils::pathToString( meshPath.filename() ),
                MR::systemToUtf8( ec.message() ) ) );
        rescanLibrary_();
        return;
    }

    Logs::info( "Attachments library editor: {} deleted", PathUtils::pathToString( meshPath ) );
    closeShape_();
    removeEmptyFolders_( meshPath.parent_path() );
    if ( temporaryLibraryFolder_ )
        temporaryLibraryChanged_ = true;
    rescanLibrary_();
}

void AttachmentsLibraryEditorPlugin::removeEmptyFolders_( const std::filesystem::path& folder ) const
{
    std::error_code ec;
    for ( std::filesystem::path emptyCandidate = folder;
          emptyCandidate != libraryFolder_ && emptyCandidate.has_relative_path();
          emptyCandidate = emptyCandidate.parent_path() )
        if ( !std::filesystem::is_empty( emptyCandidate, ec ) || ec || !std::filesystem::remove( emptyCandidate, ec ) )
            break;
}

std::string AttachmentsLibraryEditorPlugin::currentShapeFolder_() const
{
    const std::filesystem::path relativeFolder = pathToAttachment_.parent_path().lexically_relative( libraryFolder_ );
    return relativeFolder == "." ? std::string() : PathUtils::pathToString( relativeFolder );
}

void AttachmentsLibraryEditorPlugin::resetShapeLocationInputs_()
{
    shapeNameInput_ = PathUtils::pathToString( pathToAttachment_.stem() );
    shapeFolderInput_ = currentShapeFolder_();
}

void AttachmentsLibraryEditorPlugin::updatePosition_(
    const MR::Mesh& mesh, const MR::Vector3f& pickPoint, const bool onFacet )
{
    const MR::MeshProjectionResult mpr = MR::findProjection( pickPoint, mesh );
    const MR::MeshTriPoint mtp = mpr.mtp( mesh.topology );
    const MR::FaceId& pickedFace = mpr.proj.face;
    // Convert to mtp to find better normal in case we placed point not to facet.
    // Some attachments to not have facets ( just triangles approximating curvy surface like "Activator type 8.stl"
    // file.)
    MR::Vector3f n = onFacet ? mesh.normal( pickedFace ) : mesh.normal( mtp );

    MR::FaceBitSet fbvTouching = sDetectTouchingRegion( mesh, n, pickedFace );
    assert( fbvTouching.test( pickedFace ) );
    MR::VertBitSet vbvTouching = MR::getIncidentVerts( mesh.topology, fbvTouching );

    currentAttachment_->selectFaces( fbvTouching );

    MR::Mesh selectedCopy;
    selectedCopy.addMeshPart( { mesh, &fbvTouching } );

    // Little subdivision to get comparable triangles for better directions detection
    MR::SubdivideSettings subdivideSettings;
    subdivideSettings.maxEdgeLen = 0.1f;
    subdivideSettings.maxEdgeSplits = 10000000;
    MR::subdivideMesh( selectedCopy, subdivideSettings );

    MR::PointAccumulator accum;
    // This is more stable than just vertices (weights used inside proportional to triangles area)
    MR::accumulateFaceCenters( accum, selectedCopy );

    MR::AffineXf3f xf = accum.getBasicXf3f();
    std::array<MR::Vector3f, 3> candidates = {
        xf.A * MR::Vector3f::plusX(), xf.A * MR::Vector3f::plusY(), xf.A * MR::Vector3f::plusZ() };

    auto bestPerpendicularIt = std::min_element(
        std::begin( candidates ), std::end( candidates ), [&n]( const MR::Vector3f& dir1, const MR::Vector3f& dir2 )
        { return std::abs( MR::dot( n, dir1 ) ) < std::abs( MR::dot( n, dir2 ) ); } );

    // We just do not know which perpendicular stands for up-down
    // User must fix it manually.
    MR::Vector3f upDir = *bestPerpendicularIt;
    // Ensure strict perpendicularity
    upDir = VectorUtils::normalComponentOfTo( upDir, n ).normalized();

    // User may be not very accurate in clicking central point
    // Lets improve it.
    MR::Vector3f centralPoint = MR::findProjection( xf( MR::Vector3f() ), mesh ).proj.point;
    attachmentBasis_.emplace( DataModel::AttachmentBasis{ .point = centralPoint, .toothDir = n, .upDir = upDir } );
}

void AttachmentsLibraryEditorPlugin::updateBasisGfx_()
{
    const DataModel::AttachmentBasis& basis = attachmentBasis_.value();

    removeBasisGfx_();

    basisGfx_ = std::make_shared<MR::Object>();
    currentAttachment_->addChild( basisGfx_ );
    std::shared_ptr<MR::ObjectMesh> sphereGfx = std::make_shared<MR::ObjectMesh>();
    sphereGfx->setPickable( false );
    sphereGfx->setAncillary( true );
    sphereGfx->setFrontColor( MR::Color::green(), false );
    std::shared_ptr<MR::Mesh> sphereMesh = std::make_shared<MR::Mesh>( MR::makeUVSphere( 0.05f ) );
    sphereMesh->transform( MR::AffineXf3f::translation( basis.point ) );
    sphereGfx->setMesh( std::move( sphereMesh ) );

    basisGfx_->addChild( sphereGfx );

    auto addAxisGfx = []( MR::Object& parent, const MR::Vector3f& c, const MR::Vector3f& dir, const char caption[] )
    {
        constexpr float cAxisLength = 5.f;
        std::shared_ptr<MR::ObjectLines> dirGfx = std::make_shared<MR::ObjectLines>();
        dirGfx->setPickable( false );
        dirGfx->setAncillary( true );
        MR::Vector3f endPoint = c + cAxisLength * dir;
        dirGfx->setPolyline( std::make_shared<MR::Polyline3>( MR::Contours3f{ { c, endPoint } } ) );
        std::shared_ptr<MR::ObjectLabel> dirLabel = std::make_shared<MR::ObjectLabel>();
        dirLabel->setLabel( MR::PositionedText( caption, endPoint ) );
        dirGfx->addChild( dirLabel );
        parent.addChild( dirGfx );
    };

    addAxisGfx( *basisGfx_, basis.point, basis.upDir, _tr( "Up" ) );
    addAxisGfx( *basisGfx_, basis.point, MR::cross( basis.toothDir, basis.upDir ), _tr( "Right" ) );
    addAxisGfx( *basisGfx_, basis.point, -basis.toothDir, _tr( "From tooth" ) );
}

void AttachmentsLibraryEditorPlugin::removeBasisGfx_()
{
    if ( basisGfx_ )
    {
        basisGfx_->detachFromParent();
        basisGfx_.reset();
    }
}

void AttachmentsLibraryEditorPlugin::makeAttachmentObj_( std::shared_ptr<MR::Mesh> mesh )
{
    if ( currentAttachment_ )
    {
        currentAttachment_->detachFromParent();
        currentAttachment_.reset();
    }
    currentAttachment_ = std::make_shared<MR::ObjectMesh>();
    currentAttachment_->setMesh( std::move( mesh ) );
    currentAttachment_->setFlatShading( true );
    currentAttachment_->setFrontColor( MR::Color( 0.7f, 0.7f, 1.f ), false );
    MR::SceneRoot::get().addChild( currentAttachment_ );
}

void AttachmentsLibraryEditorPlugin::drawVolumeModifierChoice_()
{
    using VolumeModificationType = DataModel::Attachment::VolumeModificationType;
    constexpr std::array cVolumeModificationTypes = {
        VolumeModificationType::VOLUME_ADD, VolumeModificationType::VOLUME_SUBTRACT,
        VolumeModificationType::NO_VOLUME_MODIFICATION };
    std::vector<std::string> optionNames;
    for ( const VolumeModificationType type : cVolumeModificationTypes )
        optionNames.push_back( sVolumeModificationName( type ) );
    int chosenIndex =
        int( std::ranges::find( cVolumeModificationTypes, volumeModificationParams_.defaultVolumeModificationType ) -
             cVolumeModificationTypes.begin() );
    if ( SI::UI::combo( ( s_tr( "Volume modification" ) + "##editor" ).c_str(), &chosenIndex, optionNames ) )
    {
        volumeModificationParams_.defaultVolumeModificationType = cVolumeModificationTypes[chosenIndex];
        currentShapeChanged_ = true;
    }
}

MR_REGISTER_RIBBON_ITEM( AttachmentsLibraryEditorPlugin )
