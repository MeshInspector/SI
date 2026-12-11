import os

SI_APP_DIR = os.getenv("SI_APP_DIR", "..\\build\\Release_x64")
SI_EXE_PATH = SI_APP_DIR + "\\SmileInspectorApp.exe"

SI_CLI_APP_DIR = os.getenv("SI_CLI_APP_DIR", "..\\build\\Release_x64_console")
SI_CLI_EXE_PATH = SI_CLI_APP_DIR + "\\SmileInspectorConsole.exe"

CASES_DIR = "cases/"
SCANS_DIR = "scans/"
AUXFILES_DIR = "auxillary/"
CONSOLE_PARSER_DATA_DIR = "console_parser_data/"

INITIAL_CASE = "1_Initial.zip"
CASE_WITH_OF_DIRECTIONS_SET = "2_OF_set.zip"
SEGMENTED_CASE = "3_Segmented.zip"
MATCHED_CASE = "4_Matched.zip"
STAGING_CASE = "Before_Staging.zip"
FIPOS_CASE = "Before_FiPos.zip"
EXPORTED_FILE = "exported.zip"
FIPOS_ARCH_DESIGN = 'FIPOS_ARCH_DESIGN'
COMMON_CASE = "case_si_3190594261.zip"

CASE_v1_0_0_113 = "v1.0.0.113.zip"
CASE_v1_0_7_158 = "v1.0.7.158.zip"
CASE_v1_0_7_185 = "v1.0.7.185.zip"

SI_WEBSITE = "smileinspector.io"

LOWER_SCAN = "Jaw_Lower.ply"
UPPER_SCAN = "Jaw_Upper.ply"
LOWER_SCAN_P7235 = "P7235_lower.ctm"
UPPER_SCAN_P7235 = "P7235_upper.ctm"

AUX_FILE1 = "patient_photo.jpg"
AUX_FILE2 = "xray-left.jpg"

TEMP_FOLDER_ENV = "TESTCASE_TMP_PATH"
SI_TEST_CASE = 'SI_TEST_CASE'
SI_STAGE_STRATEGY = 'SI_STAGE_STRATEGY'
SI_CASE_TYPE = 'SI_CASE_TYPE'
SI_CASE_NAME = 'SI_CASE_NAME'

CASE_CREATED_MARKER = "case_created.flag"