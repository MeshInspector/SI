#pragma once

#include "MRMesh/MRMeshFwd.h" // _t, the compile-time marker xgettext extracts by

// English source strings for user-facing UI/error text. `_t(...)` is a
// compile-time no-op that marks the literal for xgettext extraction into
// the SmileInspector.pot — the constant itself still holds the raw
// English string (`translate_noop` returns its argument unchanged).
// Translate at the display site via `s_tr(CONSTANT)` / `_tr(CONSTANT)`.
//
// A name ending in _FMT holds a format string: it carries {} and is filled in at the display site with
// `fmt::format( f_tr( CONSTANT ), … )`. The suffix is the only warning a caller gets - a format string
// passed to `s_tr` and shown as it stands prints the braces, and a plain string handed to `fmt::format`
// with arguments does not compile. Nothing else in a name says so, and two neighbours may differ by the
// placeholder alone, as the pair about a locked case below does.
constexpr const char* APPLICATION_IS_NOT_INITIALIZED = _t( "Application is not initialized" );
constexpr const char* CHECKER_NO_CASE_OPENED = _t( "No case opened" );
constexpr const char* CHECKER_NO_CASE_OPENED_FROM_CMS = _t( "Case opened locally" );
constexpr const char* ERROR_WEB_AUTH_NOT_ENABLED = _t( "Web authorization is not enabled." );
constexpr const char* ERROR_FILE_NOT_FOUND_ON_SERVER = _t( "File not found on server." );
constexpr const char* NO_PERMISSION = _t( "Not enough permissions." );
constexpr const char* CBCT_LOADING = _t( "CBCT scan is being loaded..." );
constexpr const char* CASE_CMS_CODE_NOT_SET = _t( "Case management service code is not set." );
constexpr const char* CASE_ALREADY_LOCKED_BY_CURRENT_USER = _t( "Case is already locked by current user." );
constexpr const char* CASE_ALREADY_LOCKED_BY_ANOTHER_USER = _t( "Case is already locked by another user." );
// the same two, for where the message stands on its own and nothing around it says which case it is about
constexpr const char* CASE_ALREADY_LOCKED_BY_CURRENT_USER_FMT = _t( "Case {} is already locked by current user." );
constexpr const char* CASE_ALREADY_LOCKED_BY_ANOTHER_USER_FMT = _t( "Case {} is already locked by another user." );
constexpr const char* CASE_IS_OPEN_FMT =
    _t( "Case {} is open. Close it, with or without saving, before opening another one." );
constexpr const char* CASE_IS_OPEN_ELSEWHERE_FMT = _t( "Case {} is open in another window or tab." );
constexpr const char* CASE_FROM_LINK_IS_OPENING_FMT = _t( "Case {} from the link is being opened." );
constexpr const char* AUTOSAVE_COPY_IS_LOOKED_FOR = _t( "The autosave copy is being looked for." );
constexpr const char* CASE_IS_LOOKED_UP_IN_CLOUD = _t( "The case is being looked up in the cloud." );
constexpr const char* CASE_IS_OPENING = _t( "A case is being opened." );
// A step of the workflow that reaches a service says this one; the two below it name their own step and
// are what a dialog writes on its own button
constexpr const char* CURRENT_USER_IS_NOT_AUTHORIZED = _t( "Current user is not authorized." );
// and why an automatic run passed a step by: this product does not drive that one itself
constexpr const char* STEP_IS_NOT_RUN_AUTOMATICALLY = _t( "This step is not run automatically." );
constexpr const char* CURRENT_USER_IS_NOT_AUTHORIZED_TO_PERFORM_AI_ARTICULATION =
    _t( "Current user is not authorized to perform AI articulation." );
constexpr const char* CURRENT_USER_IS_NOT_AUTHORIZED_TO_PERFORM_AI_SEGMENTATION =
    _t( "Current user is not authorized to perform AI segmentation." );
constexpr const char* CASE_WAS_SAVED_INCORRECT =
    _t( "Saving case file was interrupted. The last successful version will be opened." );
constexpr const char* NO_DEFAULT_TEETH_LIBRARY = _t( "No default teeth library." );
constexpr const char* DEFAULT_TEETH_LIBRARY_LOADING = _t( "Default teeth library is being loaded..." );
constexpr const char* NO_TEETH_LIBRARIES_FOR_CURRENT_CASE_TYPE = _t( "No teeth libraries for current case type." );
constexpr const char* CASE_MANAGEMNT_SERVICE_UNSUPPORTED = _t( "Case Mangement Service unsupported." );
constexpr const char* MANIFEST_FILE_NAME = "manifest.json"; // serialization key, not user-facing
constexpr const char* ATTACHMENT_BASIS = "AttachmentBasis"; // serialization key
constexpr const char* VOLUME_MODIFICATION_PARAMS = "VolumeModificationParams"; // serialization key
// settings key, not user-facing: Open Case and import of New Case remember one folder of case files under it
constexpr const char* KEY_LAST_CASE_ZIP = "LastCaseZipOpenCase";
constexpr const char* TOOLTIP_OPEN_CASE_ON_CMS_PORTAL = _t( "Open case on Case Management Service portal." );
constexpr const char* TOOLTIP_OPEN_CASES_CMS_PORTAL = _t( "Open Case Management Service portal." );
constexpr const char* TOOLTIP_OPEN_CASE_FOLDER = _t( "Open the case folder on this computer." );
constexpr const char* TOOLTIP_OPEN_LCS_PANEL = _t( "Open Local Cache Server control panel." );
constexpr const char* LCS_NOT_RUNNING = _t( "Local Cache Server is not running." );
constexpr const char* LCS_CASE_HAS_NO_FOLDER = _t( "This case has no folder on this computer." );
constexpr const char* LCS_CASE_FOLDER_NOT_FOUND = _t( "The folder of this case was not found." );
constexpr const char* LCS_UNEXPECTED_ANSWER = _t( "Local Cache Server gave an unexpected answer." );
constexpr const char* LCS_CASE_IS_SYNCHRONIZING =
    _t( "The case is being synchronized. Its folder will be available when synchronization is finished." );
constexpr const char* REVISION_IS_LOCKED = _t( "Setup is locked." );
constexpr const char* REVISION_CANT_BE_UNLOCKED = _t( "Setup can't be unlocked." );
constexpr const char* NO_REVISIONS_READY_TO_EXPORT_TO_VIEWER = _t( "No setups ready for export to Doctor Viewer." );
constexpr const char* REVISION_IS_NOT_READY_TO_EXPORT = _t( "Setup is not ready for export." );
constexpr const char* REVISION_EXPORT_EVERY_SAVING = _t( "Export setups to Doctor Viewer on every save case" );

// What the AI articulation is doing, and why it stopped: the processor keeps one of these as its status.
// The log prints it as it stands, the progress bar passes it through s_tr.
constexpr const char* AI_ARTICULATION_NO_JAW_PAIR = _t( "No jaw pair set for articulation" );
constexpr const char* AI_ARTICULATION_NO_BOTH_SCANS = _t( "Jaw pair must have lower and upper jaw scans" );
constexpr const char* AI_ARTICULATION_NO_OCCLUSAL_DIRECTION = _t( "No occlusal direction set for the jaw pair" );
constexpr const char* AI_ARTICULATION_FAILED = _t( "Failed to articulate jaws." );
constexpr const char* AI_ARTICULATION_TIMED_OUT = _t( "Articulation waiting timed out." );
constexpr const char* AI_JOB_STAGE_ENCODE_SCANS = _t( "Encode scans" );
constexpr const char* AI_ARTICULATION_STAGE_REQUEST = _t( "Request for articulation" );
constexpr const char* AI_JOB_STAGE_UPLOAD_SCANS = _t( "Upload scans" );
constexpr const char* AI_ARTICULATION_STAGE_START_JOB = _t( "Start articulation job" );
constexpr const char* AI_ARTICULATION_STAGE_CHECK_STATUS = _t( "Check articulation job status" );
constexpr const char* AI_ARTICULATION_STAGE_DOWNLOAD_RESULT = _t( "Downloading articulation result" );
constexpr const char* AI_JOB_STAGE_FINISHED = _t( "Finished" ); // both jobs end the same way

// The same for the AI segmentation: what it is doing, and why it stopped.
constexpr const char* AI_SEGMENTATION_NO_JAW = _t( "No jaw set for segmentation" );
constexpr const char* AI_SEGMENTATION_NO_UPPER_JAW = _t( "No upper jaw set for segmentation" );
constexpr const char* AI_SEGMENTATION_NO_LOWER_JAW = _t( "No lower jaw set for segmentation" );
constexpr const char* AI_SEGMENTATION_SCANS_NOT_EXPORTED = _t( "Failed to export the scans to a file." );
constexpr const char* AI_SEGMENTATION_FAILED = _t( "Failed to segment the scans." );
constexpr const char* AI_SEGMENTATION_TIMED_OUT = _t( "Segmentation waiting timed out." );
constexpr const char* AI_SEGMENTATION_UNKNOWN_RESULT = _t( "Downloaded an unknown result." );
constexpr const char* AI_SEGMENTATION_RESULT_NOT_PARSED = _t( "Failed to parse the result." );
constexpr const char* AI_SEGMENTATION_STAGE_REQUEST = _t( "Request for segmentation" );
constexpr const char* AI_SEGMENTATION_STAGE_START_JOB = _t( "Start segmentation" );
constexpr const char* AI_SEGMENTATION_STAGE_WAIT = _t( "Wait for segmentation result" );
constexpr const char* AI_SEGMENTATION_STAGE_DOWNLOAD_RESULT = _t( "Download result" );
constexpr const char* AI_SEGMENTATION_STAGE_PARSE_RESULT = _t( "Parse result" );

constexpr const char* NEWCASE_DIALOG_DROP_AREA_HEADER_INTRAORAL_SCANS = _t( "Intraoral scans" );
constexpr const char* NEWCASE_DIALOG_DROP_AREA_HEADER_CBCT_SCAN = _t( "CBCT scan" );
constexpr const char* NEWCASE_DIALOG_DROP_AREA_HEADER_SUPPLEMENTARY_FILES = _t( "Patient photos, X-rays" );
constexpr const char* NEWCASE_DIALOG_DROP_AREA_TYPE_SCAN_FILES = _t( "STL, PLY, OBJ, CTM files" );
constexpr const char* NEWCASE_DIALOG_DROP_AREA_TYPE_CBCT_FILES = _t( "DICOM files" );
constexpr const char* NEWCASE_DIALOG_DROP_AREA_DROP_FILES_TO_UPLOAD_IT = _t( "Drop file to upload it" );
constexpr const char* NEWCASE_DIALOG_DROP_AREA_DRAG_FILE_TO_UPLOAD_IT = _t( "Drag file to upload it" );
constexpr const char* NEWCASE_DIALOG_DROP_AREA_IMPORT_CASE = _t( "ZIP case file" );

constexpr const char* OPENCASE_DIALOG_DROP_AREA_DROP_FILES_TO_OPEN_IT = _t( "Drop file to open it" );
constexpr const char* OPENCASE_DIALOG_TOOLTIP_CASES_FULL_TEXT_SEARCH = _t( "Full-text search." );
constexpr const char* OPENCASE_DIALOG_TOOLTIP_OPEN_CASE_BY_CLOUD_ID_DIRECTLY = _t( "Open case directly by cloud ID." );
constexpr const char* OPENCASE_DIALOG_BTN_PULL = _t( "Open" );
constexpr const char* OPENCASE_DIALOG_BTN_PREVIEW = _t( "Preview" );
constexpr const char* OPENCASE_DIALOG_BTN_SEARCH = _t( "Search" );
constexpr const char* OPENCASE_DIALOG_BTN_OPEN_BY_CLOUD_ID = _t( "Open by cloud ID" );
constexpr const char* OPENCASE_DIALOG_BTN_OPEN_LOCAL = _t( "Open" );
constexpr const char* NO_CMS_AVAILABLE_FOR_CASE =
    _t( "Case wasn't loaded from CMS, or network communication is disabled." );

constexpr const char* NO_VALID_COMMENT_ID = _t( "Invalid or unexisting comment ID." );
constexpr const char* NO_VALID_COMMENT = _t( "Comment is empty." );

constexpr const char* NO_SETUP_IN_CASE = _t( "No setups in case" );

constexpr const char* NO_IPR_IN_SETUP = _t( "No IPR in this setup." );
constexpr const char* NOT_AVAILABLE_IN_COMPACT_MODE = _t( "Not available in compact mode" );
constexpr const char* NO_CT_BONES_IN_SETUP = _t( "No CT bones in setup" );
constexpr const char* NO_CT_BONE_UPPER_IN_SETUP = _t( "No upper CT bone in setup" );
constexpr const char* NO_CT_BONE_LOWER_IN_SETUP = _t( "No lower CT bone in setup" );
constexpr const char* NO_PONTICS_IN_SETUP = _t( "No pontics in setup" );
constexpr const char* NO_PONTICS_UPPER_IN_SETUP = _t( "No upper pontics in setup" );
constexpr const char* NO_PONTICS_LOWER_IN_SETUP = _t( "No lower pontics in setup" );
constexpr const char* NO_ATTACHMENTS_IN_SETUP = _t( "No attachments in setup" );

constexpr const char* NO_FILLERS_IN_SETUP = _t( "No fillers in setup" );
constexpr const char* NO_FILLERS_UPPER_IN_SETUP = _t( "No upper fillers in setup" );
constexpr const char* NO_FILLERS_LOWER_IN_SETUP = _t( "No lower fillers in setup" );

constexpr const char* NO_ALIGNERS_IN_SETUP = _t( "No aligners in setup" );
constexpr const char* NO_ALIGNERS_UPPER_IN_SETUP = _t( "No upper aligners in setup" );
constexpr const char* NO_ALIGNERS_LOWER_IN_SETUP = _t( "No lower aligners in setup" );

constexpr const char* NO_PRINTABLE_MODELS_IN_SETUP = _t( "No printable models in setup" );
constexpr const char* NO_PRINTABLE_MODELS_UPPER_IN_SETUP = _t( "No upper printable models in setup" );
constexpr const char* NO_PRINTABLE_MODELS_LOWER_IN_SETUP = _t( "No lower printable models in setup" );

constexpr const char* NO_PRINTABLE_MATRICES_IN_SETUP = _t( "No printable matrices in setup" );
constexpr const char* NO_PRINTABLE_MATRICES_UPPER_IN_SETUP = _t( "No upper printable matrices in setup" );
constexpr const char* NO_PRINTABLE_MATRICES_LOWER_IN_SETUP = _t( "No lower printable matrices in setup" );

constexpr const char* NO_JAW_IN_SETUP = _t( "No jaws in setup" );
constexpr const char* NO_JAW_UPPER_IN_SETUP = _t( "No upper jaw in setup" );
constexpr const char* NO_JAW_LOWER_IN_SETUP = _t( "No lower jaw in setup" );

constexpr const char* NO_ORIGINAL_SCAN_IN_SETUP = _t( "No original scans in setup" );
constexpr const char* NO_ORIGINAL_SCAN_UPPER_IN_SETUP = _t( "No upper original scan in setup" );
constexpr const char* NO_ORIGINAL_SCAN_LOWER_IN_SETUP = _t( "No lower original scan in setup" );

constexpr const char* NO_JAW_SCAN_IN_SETUP = _t( "No jaw scans in setup" );
constexpr const char* NO_JAW_SCAN_UPPER_IN_SETUP = _t( "No upper jaw scan in setup" );
constexpr const char* NO_JAW_SCAN_LOWER_IN_SETUP = _t( "No lower jaw scan in setup" );

constexpr const char* NO_GINGIVA_SCAN_IN_SETUP = _t( "No gingiva scans in setup" );
constexpr const char* NO_GINGIVA_SCAN_UPPER_IN_SETUP = _t( "No upper gingiva scan in setup" );
constexpr const char* NO_GINGIVA_SCAN_LOWER_IN_SETUP = _t( "No lower gingiva scan in setup" );

constexpr const char* NO_GINGIVA_IN_SETUP = _t( "No gingivas in setup" );
constexpr const char* NO_GINGIVA_UPPER_IN_SETUP = _t( "No upper gingiva in setup" );
constexpr const char* NO_GINGIVA_LOWER_IN_SETUP = _t( "No lower gingiva in setup" );

constexpr const char* NO_TEETH_IN_SETUP = _t( "No teeth in setup" );
constexpr const char* NO_TEETH_UPPER_IN_SETUP = _t( "No upper teeth in setup" );
constexpr const char* NO_TEETH_LOWER_IN_SETUP = _t( "No lower teeth in setup" );

constexpr const char* NO_CT_TEETH_IN_SETUP = _t( "No CT teeth in setup" );
constexpr const char* NO_CT_TEETH_UPPER_IN_SETUP = _t( "No upper CT teeth in setup" );
constexpr const char* NO_CT_TEETH_LOWER_IN_SETUP = _t( "No lower CT teeth in setup" );

constexpr const char* NO_VENEER_UNITS_IN_SETUP = _t( "No veneer units in setup" );
constexpr const char* NO_VENEER_UNITS_UPPER_IN_SETUP = _t( "No upper veneer units in setup" );
constexpr const char* NO_VENEER_UNITS_LOWER_IN_SETUP = _t( "No lower veneer units in setup" );

constexpr const char* NO_ARCH_IN_SETUP = _t( "No arches in setup" );
constexpr const char* NO_ARCH_UPPER_IN_SETUP = _t( "No upper arch in setup" );
constexpr const char* NO_ARCH_LOWER_IN_SETUP = _t( "No lower arch in setup" );

constexpr const char* NO_NIGHTGUARD_IN_SETUP = _t( "No nightguards in setup" );
constexpr const char* NO_NIGHTGUARD_UPPER_IN_SETUP = _t( "No upper nightguard in setup" );
constexpr const char* NO_NIGHTGUARD_LOWER_IN_SETUP = _t( "No lower nightguard in setup" );

constexpr const char* NO_VENEER_IN_SETUP = _t( "No veneers in setup" );
constexpr const char* NO_VENEER_UPPER_IN_SETUP = _t( "No upper veneers in setup" );
constexpr const char* NO_VENEER_LOWER_IN_SETUP = _t( "No lower veneers in setup" );

constexpr const char* NO_VENEER_MIN_THICKNESS_IN_SETUP = _t( "No veneer minimum thickness in setup" );
constexpr const char* NO_VENEER_MIN_THICKNESS_UPPER_IN_SETUP = _t( "No upper veneer minimum thickness in setup" );
constexpr const char* NO_VENEER_MIN_THICKNESS_LOWER_IN_SETUP = _t( "No lower veneer minimum thickness in setup" );

constexpr const char* NO_JAW_SCAN_SEGMENTED = _t( "Jaw scans are not segmented" );
constexpr const char* NO_JAW_SCAN_UPPER_SEGMENTED = _t( "Upper jaw scan is not segmented" );
constexpr const char* NO_JAW_SCAN_LOWER_SEGMENTED = _t( "Lower jaw scan is not segmented" );

constexpr const char* JAW_SCAN_SEGMENTED = _t( "Jaw scans are already segmented" );
constexpr const char* JAW_SCAN_UPPER_SEGMENTED = _t( "Upper jaw scan is already segmented" );
constexpr const char* JAW_SCAN_LOWER_SEGMENTED = _t( "Lower jaw scan is already segmented" );

// UI labels that live in *Layout.json controls (which xgettext does not scan), seeded here for
// extraction. Runtime lookup happens at the display site via `s_tr(...)` — LabelControl::draw for
// `label` controls, TextInputControl::draw for `mobileTitle` fields.
constexpr const char* LABEL_DOCTOR = _t( "Doctor" );
constexpr const char* LABEL_PATIENT = _t( "Patient" );
constexpr const char* LABEL_CASE_ID = _t( "Case ID" );
constexpr const char* LABEL_CREATED = _t( "Created" );
constexpr const char* LABEL_COMMENTS = _t( "Comments" );
constexpr const char* LABEL_CASE_NAME = _t( "Case Name" );
constexpr const char* LABEL_EXTERNAL_ID = _t( "External ID" );
constexpr const char* LABEL_PATIENT_FIRST_NAME = _t( "Patient First Name" );
constexpr const char* LABEL_PATIENT_LAST_NAME = _t( "Patient Last Name" );
constexpr const char* LABEL_DOCTOR_FIRST_NAME = _t( "Doctor First Name" );
constexpr const char* LABEL_DOCTOR_LAST_NAME = _t( "Doctor Last Name" );
constexpr const char* LABEL_COMMENT = _t( "Comment" );
constexpr const char* LABEL_CASE_INFORMATION = _t( "Case information" );
constexpr const char* LABEL_CREATE_NEW_CASE = _t( "Create New Case" );
constexpr const char* LABEL_LOAD_SCAN = _t( "Load scan" );
constexpr const char* LABEL_LOAD_ATTACHMENTS = _t( "Load attachments" );
constexpr const char* LABEL_OPTIONAL = _t( "Optional" );
constexpr const char* LABEL_REQUIRED = _t( "Required" );
constexpr const char* LABEL_PARENT_CASE_CODE = _t( "Parent case code" );

// Placeholders in *Layout.json textInput controls, seeded for extraction; looked up at the display
// site via `s_tr(placeholder)` in TextInputControl::draw.
constexpr const char* PLACEHOLDER_ENTER_CASE_NAME = _t( "Enter case name" );
constexpr const char* PLACEHOLDER_ENTER_CASE_CODE = _t( "Enter case code" );
constexpr const char* PLACEHOLDER_FIRST_NAME = _t( "First Name" );
constexpr const char* PLACEHOLDER_LAST_NAME = _t( "Last Name" );
constexpr const char* PLACEHOLDER_LEAVE_A_COMMENT = _t( "Leave a comment" );
constexpr const char* PLACEHOLDER_OPENCASE_SEARCH = _t( "Cloud ID, Case Name, Doctor, Patient, External ID..." );

// Checkbox labels in *Layout.json, seeded for extraction; looked up in CheckboxControl::draw via s_tr.
constexpr const char* CHECKBOX_CREATE_CASE_LOCALLY = _t( "Create case locally" );
constexpr const char* CHECKBOX_UPLOAD_TO_SERVER = _t( "Upload to server" );

// Button labels in *Layout.json, seeded for extraction; looked up in ButtonControl::draw via s_tr.
constexpr const char* BUTTON_CANCEL = _t( "Cancel" );
constexpr const char* BUTTON_CREATE_CASE = _t( "Create Case" );
constexpr const char* BUTTON_ATTACH_FILE = _t( "Attach file" );
constexpr const char* BUTTON_LOAD = _t( "Load" );

constexpr const char* OPERATION_WAS_CANCELED = _t( "Operation was canceled" );

// Why MeshLib's Undo / Redo items report themselves unavailable. The strings live in MRHistoryMenuItems
// and carry no marker there, so they are seeded here; TopPanelPlugin translates the reason it gets back.
constexpr const char* NOTHING_TO_UNDO = _t( "Nothing to undo." );
constexpr const char* NOTHING_TO_REDO = _t( "Nothing to redo." );
