#pragma once

#include "DataModelUtils/CaseManagementScans.h"
#include "DataModelUtils/PermissionsUtils.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRViewerEventsListener.h"
#include "MRViewer/MRViewerPlugin.h"

struct NewCaseDialogStyle;
class CaseTypeCreationSettings;
enum NewCaseDragDropTarget
{
    None,
    Dialog,
    UpperScan,
    LowerScan,
    CBCT,
    JawScans,
    SupplementaryFile,
    ImportCase
};
namespace Utils
{
namespace Platform
{
class ClipboardProvider;
}
} // namespace Utils
namespace HelpersUI
{
struct FrameControl;
}

namespace CaseManagement
{
struct Scan;
}

namespace WebServices
{
struct CaseDataResult;
}

class NewCasePlugin
  : public MR::ViewerPlugin,
    public MR::MultiListener<
        MR::PreDrawListener, MR::DragDropListener, MR::DragEntranceListener, MR::DragEndListener, MR::DragOverListener>
{
public:
    virtual ~NewCasePlugin() = default;

    // MR::ViewerPlugin overrides
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    // own API
    void showNewCaseDialog();
    // opens the dialog in Refinement mode for the given parent case, already filled in from its card
    void showNewCaseDialogForRefinement( const WebServices::CaseDataResult& parentCase );
private:
    // MR::PreDrawListener overrides
    virtual void preDraw_() override;
    // MR::DragDropListener overrides
    virtual bool dragDrop_( const std::vector<std::filesystem::path>& paths ) override;
    virtual void dragEntrance_( bool enter ) override;
    virtual bool onDragEnd_( MR::MouseButton button, int modifiers ) override;
    virtual bool dragOver_( int x, int y ) override;

    void onCreate_();
    void onImport_();
    void onCreateOrImport_();
    void hideDialog_();

    bool isNeedToCreateCaseOnServer_() const;
    void createCaseFiles_(
        const bool onServer, const std::vector<CaseManagement::Scan>& scans, const bool uploadScans,
        const bool uploadCBSTScans );
    void onCaseCreated_() const; // launch after successful case creation

    MR::Expected<std::string> updateCaseStrategyAndRestrictions_();

    // track visibility state
    bool newCaseDialogVisible_ = false;

    std::filesystem::path upperScan_;
    std::filesystem::path lowerScan_;
    std::filesystem::path scansFolderPath_;
    std::filesystem::path importFilePath_;

    std::filesystem::path cbctFolderPath_;

    // take suggested path parts from last loaded file (e.g. scans or zip)
    std::filesystem::path suggestedCasePath_;
    std::string suggestedCaseName_;
    void updateFileInfo( const std::filesystem::path& path, bool forceUseFileName = false ); // SP:: use true for import
    void updateCaseInfoOnImport( const std::filesystem::path& path );

    bool drawActionButton_( const std::string& name, const MR::Vector2f& size = { 0.f, 0.f } );
    bool drawJawScanButton_(
        const NewCaseDragDropTarget dropAreaType, std::filesystem::path& scanFile, const ImVec2& size );
    bool drawJawScansFolderButton_( std::filesystem::path& jawScansFolder, const ImVec2& size );
    bool drawCBCTScanButton_( std::filesystem::path& cbctFolder, const ImVec2& size );
    void drawCaseTypeSelectionArea_( const ImVec2& parentRect );
    void drawImportLocalCaseArea_( const ImVec2& parentRect );
    // why a case file may not be taken for import, translated; empty when it may. For zone, drop and import alike
    std::string importForbiddenReason_();
    void drawJawLoadingArea_( const JawType jawType, const ImVec2& rect );
    void drawLabelForScanButton_(
        const std::string& label, const ImVec2& controlRect, bool bigText, float yOffset, const MR::Color& color );
    void drawSupplementaryData_( const ImVec2& size );
    void drawSupplementaryTable_( const ImVec2& pos );

    std::string getText( const std::string& controlID ) const;
    bool setText( const std::string& controlID, const std::string& text ) const;

    void setCaseType_( const Utils::CaseType caseType );
    std::string getCaseName() const;
    void setCaseName( const std::string& newName );

    // fills Patient, Doctor and the case name from the parent case fetched by the code in
    // parentCaseCodeInput
    void loadParentCase_();
    // the code in parentCaseCodeInput without the blanks around it, the one Load and Create send
    std::string parentCaseCode_() const;
    // why the parent case code cannot be sent, empty when it can or is not typed yet
    std::string malformedParentCaseCodeReason_() const;
    // drops what the parent case filled in, so its data does not leak into a non-refinement case
    void resetParentCase_();
    // whether the case name belongs to the parent and must stay untouched, including before Load when
    // the parent is not known yet; see the definition for the two cases where it is released
    bool isCaseNamePinnedToParent_() const;
    // draws the pending error or warning; nested inside the dialog it leaves it visible behind
    void drawPendingModals_( const bool restoreDialogAfterClose );

    bool loadIOScansFolder_( const std::filesystem::path& folder );

    std::unique_ptr<NewCaseDialogStyle> style_;
    std::unique_ptr<CaseTypeCreationSettings> caseSpecificSettings_;
    std::unique_ptr<HelpersUI::FrameControl> layout_;
    NewCaseDragDropTarget dragTarget_ = NewCaseDragDropTarget::None;
    bool dragActive_ = false;
    ImVec2 dragPos_;
    CaseManagement::InitialScansCleanUpSettings initialScansCleanUpSettings_;
    Utils::CaseType caseType_ = Utils::CaseType::Orthodontical;
    bool refinement_ = false;
    // buttonIconicUniqueSvg writes ownValue into the bound int on every press, so the highlight cannot be
    // the state itself and needs this mirror of refinement_
    int refinementButtonValue_ = 0;
    // code the patient and doctor fields were filled from; empty while nothing is loaded
    std::string loadedParentCode_;
    // name that came with the parent case, kept apart from the input so that typing into an
    // unpinned field does not make it look pinned
    std::string loadedParentCaseName_;
    // parent code seen on the previous frame, to catch the user editing it; the clearing it triggers has
    // to be edge-driven, otherwise the fields could never be typed in again
    std::string lastSeenParentCode_;

    std::string treatmentPlanStrategy_;
    DentalContainer<DataModel::ClinicalRestriction> treatmentRestrictions_;
    DentalContainer<DataModel::ClinicalRestriction> stageRestrictions_;

    bool createCaseLocally_ = false;
    bool uploadCBCTScan_ = false;

    std::vector<std::filesystem::path> supplementaryFiles_;

    std::string error_;
    std::string warning_;
    enum class Mode
    {
        Create,
        Import,
        Unknown // Both alowed
    } mode_ = Mode::Unknown;
    void updateMode_();
    bool allowAddFileForCreateCase();
    bool allowAddFileForImportCase();
};

class RibbonNewCasePlugin : public MR::RibbonMenuItem, public Permissions::PermissionChecker
{
public:
    RibbonNewCasePlugin();
    virtual ~RibbonNewCasePlugin();

    static RibbonNewCasePlugin* instance();

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override;
};
