#include "ExportFilesNaming.h"

#include "DataModel/TemplatePlaceholders.h"

#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRConfig.h"

namespace
{
// user config key of the format picked in Export -> Advanced
constexpr const char* cUserModelExtensionKey = "ExportModelFileExtension";

constexpr size_t cMaxFileNameBytes = 255;
constexpr size_t cMaxCaseFieldBytes = 64; // the case name and the initials leave the stage and the jaw within the limit

std::string caseFieldForFilename( std::string caseField )
{
    PathUtils::truncateUtf8( caseField, cMaxCaseFieldBytes );
    return caseField;
}

const std::string& getExportModelExtensionDefault()
{
#ifdef __EMSCRIPTEN__
    return MLHelpers::getConfig<std::string, "technical.Export.ModelExtensionWeb">();
#else
    return MLHelpers::getConfig<std::string, "technical.Export.ModelExtension">();
#endif
}
} // namespace

namespace CaseExport
{

const std::vector<std::string>& getExportModelPossibleExtensions()
{
    return MLHelpers::getConfig<std::vector<std::string>, "technical.Export.ModelPossibleFileExtensions">();
}

std::string getExportModelExtension()
{
    const Json::Value userExtension = MR::Config::instance().getJsonValue( cUserModelExtensionKey );
    if ( userExtension.isString() )
    {
        // a format dropped from the offered ones falls back to the application default
        const auto& possibleExtensions = getExportModelPossibleExtensions();
        if ( std::ranges::find( possibleExtensions, userExtension.asString() ) != possibleExtensions.end() )
            return userExtension.asString();
    }
    return getExportModelExtensionDefault();
}

void setExportModelExtension( const std::string& extension )
{
    MR::Config::instance().setJsonValue( cUserModelExtensionKey, extension );
    MR::Config::instance().writeToFile();
}

bool hasContentTypePlaceholder( const std::string& prefixTemplate )
{
    // without a format only: a format may drop what tells the files apart - ${ShortContentType:-1} is "1" for the teeth
    // 11 and 21, ${ContentType:digits} empty for all - and one file would be written over another; such a template
    // gets the full type appended, as one without a type
    return prefixTemplate.find( "${ContentType}" ) != std::string::npos ||
        prefixTemplate.find( "${ShortContentType}" ) != std::string::npos;
}

static std::string makeExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& contentType,
    const std::string& shortContentType, const std::string& extension )
{
    // a template without a content type placeholder is an older preset's: the full type is appended
    const std::string fileNameTemplate =
        hasContentTypePlaceholder( prefixTemplate ) ? prefixTemplate : prefixTemplate + "_${ContentType}";

    auto placeholdersMap = DataModel::templatePlaceholders( stageAndJaw );
    // the names of the files always wrote the stages with two digits
    placeholdersMap["Stage"] = fmt::format( "{:02}", stageAndJaw.stageIndex );
    placeholdersMap["MaxStage"] = fmt::format( "{:02}", DataModel::StageController::instance().getFinal().index );
    placeholdersMap["SetupName"] = DataModel::setupNameForFilename( *jawPair );
    placeholdersMap["ContentType"] = contentType;
    placeholdersMap["ShortContentType"] = shortContentType;
    // a field of the case is cut once its format has taken what it needs: ${PatientName:digits:-5} reads the whole name
    const auto finishValue = []( const std::string& key, std::string value )
    {
        const bool ownValue = key == "SetupName" || key == "ContentType" || key == "ShortContentType";
        return ownValue ? value : caseFieldForFilename( std::move( value ) );
    };
    const std::string fileNameStem = PathUtils::sanitizeFilename(
        Utils::Strings::replacePlaceholders( fileNameTemplate, placeholdersMap, finishValue ),
        cMaxFileNameBytes - extension.size() - 1 );
    return fmt::format( "{}.{}", fileNameStem, extension );
}

std::string makePrintableModelExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return makeExportFileName( prefixTemplate, stageAndJaw, jawPair, "PrintableModel", "", getExportModelExtension() );
}

std::string makePrintableMatrixExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return makeExportFileName(
        prefixTemplate, stageAndJaw, jawPair, "PrintableMatrix", "M", getExportModelExtension() );
}

std::string makeAlignerExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return makeExportFileName( prefixTemplate, stageAndJaw, jawPair, "Aligner", "A", getExportModelExtension() );
}

std::string makeTrimlineExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& extension )
{
    return makeExportFileName( prefixTemplate, stageAndJaw, jawPair, "Trimline", "", extension );
}

std::string makeTrimlinePointsWithNormalsExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& extension )
{
    return makeExportFileName( prefixTemplate, stageAndJaw, jawPair, "Trimline", "", extension );
}

std::string makeFillerExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& name )
{
    return makeExportFileName(
        prefixTemplate, stageAndJaw, jawPair, "Filler_" + name, "F_" + name, getExportModelExtension() );
}

std::string makeAttachmentExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const std::string& name, const int index )
{
    // an exported name must not follow the UI notation, and a pontic label would collide across positions
    const std::string attachmentId = std::to_string( tid.fdi() ) + "_" + name + "_" + std::to_string( index );
    return makeExportFileName(
        prefixTemplate, stageAndJaw, jawPair, "Attachment_" + attachmentId, "A_" + attachmentId,
        getExportModelExtension() );
}

std::string makeExportToothFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid )
{
    const std::string toothFdi = std::to_string( tid.fdi() );
    return makeExportFileName(
        prefixTemplate, stageAndJaw, jawPair, "Tooth_" + toothFdi, "T_" + toothFdi, getExportModelExtension() );
}

std::string makeExportGingivaFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return makeExportFileName( prefixTemplate, stageAndJaw, jawPair, "Gingiva", "G", getExportModelExtension() );
}

std::string makeCaseJsonExportFileName()
{
    // no StageAndJaw data
    return fmt::format(
        "{}.{}",
        PathUtils::sanitizeFilename( caseFieldForFilename( DataModel::Case::instance().getCaseName() ) + "_case" ),
        "json" );
}

std::string makeCaseSummaryHtmlExportFileName( const std::string& caseId )
{
    return PathUtils::sanitizeFilename( "CaseSummary_" + caseFieldForFilename( caseId ) ) + ".html";
}

} // namespace CaseExport
