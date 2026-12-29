#include "CaseSummaryJson.h"

#include "L10nDictionary.h"

#include "DataModel/Attachment.h"

#include "Utils/FileIO.h"
#include "Utils/StringUtils.h"

namespace
{

// first upper, second lower
std::pair<int, int> sGetStagesCount( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    int maxU = std::max( 0, DataModel::getTeethStagesCount( jawPair, JawType::Upper ) - 1 );
    int maxL = std::max( 0, DataModel::getTeethStagesCount( jawPair, JawType::Lower ) - 1 );
    return { maxU, maxL };
}

} // namespace

namespace CaseSummaryJson
{

void jsonHeader( Json::Value& jsonValue, const PersonalFields personalFields )
{
    const auto& caseInst = DataModel::Case::instance();
    const std::string& caseName = caseInst.getCaseName();
    const DataModel::CaseMetadata& metadata = caseInst.getCaseMetadata();

    auto& header = jsonValue["Header"];
    header["Order"] = caseName;
    header["CaseCloudCMSId"] = caseInst.getCloudCMSId();

    if ( personalFields == PersonalFields::Included )
    {
        header["Patient First Name"] = metadata.patientFirstName;
        header["Patient Last Name"] = metadata.patientLastName;
        header["Doctor First Name"] = metadata.doctorFirstName;
        header["Doctor Last Name"] = metadata.doctorLastName;
    }

    header["Setups count"] = caseInst.getJawPairCount();
    header["Main Setup"] = caseInst.getJawPairs()[caseInst.getMainJawPairIndex()]->getRevisionName();
}

void jsonTreatmentSummary(
    [[maybe_unused]] const std::shared_ptr<DataModel::JawPair>& jawPair, [[maybe_unused]] Json::Value& jsonValue )
{}

void jsonSeparationSchema( const std::shared_ptr<DataModel::JawPair>& jawPair, Json::Value& jsonValue )
{
    auto& iprRoot = jsonValue["IPRSection"];
    auto& contactIPR = iprRoot["ContactIPR"];

    int counter = 0;
    auto iprMap = jawPair->getIPR();
    for ( const auto& contactIpr : iprMap )
    {
        auto& jsonElement = contactIPR[counter++];
        jsonElement["toothFDI"] = contactIpr.first.toothId.fdi();
        jsonElement["nextToothFDI"] = contactIpr.first.nextToothId.fdi();
        auto& iprAtStages = jsonElement["iprAtStages"];
        int ipr_counter = 0;
        for ( const auto& stageIPR : contactIpr.second )
        {
            iprAtStages[ipr_counter++][fmt::format( "{}", stageIPR.first )] = stageIPR.second;
        }
    }
}

void jsonAttachmentsSpecification( const std::shared_ptr<DataModel::JawPair>& jawPair, Json::Value& jsonValue )
{
    auto [upperStagesCount, lowerStagesCount] = sGetStagesCount( jawPair );
    auto& attachmentsRoot = jsonValue["AttachmentsSection"];
    int count = 0;
    auto teeth = DataModel::getTeeth( jawPair );
    for ( const auto& toothId : DentalBitset::Presets::allTeeth() )
    {
        int stagesCount = toothId.isLower() ? lowerStagesCount : upperStagesCount;
        auto& element = attachmentsRoot[count++];
        element["FDI"] = toothId.fdi();
        const ToothChartStatus status = DataModel::getToothStatus( jawPair, toothId );
        if ( status == ToothChartStatus::Extracted )
        {
            element["status"] = "Extracted";
            if ( const auto extractionStage = DataModel::getToothExtractionStage( jawPair, toothId ) )
                element["extractedOnStage"] = extractionStage.value();
        }
        else if ( status == ToothChartStatus::NotExist )
        {
            element["status"] = i18n::l10n( "NotExist" );
        }
        else if (
            status == ToothChartStatus::LockedFinPos || status == ToothChartStatus::Exist ||
            status == ToothChartStatus::Locked )
        {
            if ( status == ToothChartStatus::Locked )
            {
                element["status"] = i18n::l10n( "Locked" );
            }
            else
            {
                element["status"] = i18n::l10n( "Normal" );
            }

            if ( const auto& tooth = teeth[toothId] )
            {
                auto attachments = DataModel::getAttachments( tooth );
                if ( attachments.size() )
                {
                    int attachmentCount = 0;
                    auto& attachmentJsonArray = element["Attachments"];
                    for ( const auto& attachment : attachments )
                    {
                        auto& currentAttachment = attachmentJsonArray[attachmentCount++];
                        auto libName = attachment->getLibraryName();
                        auto shapeName = attachment->getShapeName();
                        const auto& xfFromShape = attachment->getXfFromShape();
                        currentAttachment["Library Name"] = libName;
                        currentAttachment["Shape Name"] = shapeName;
                        currentAttachment["Xf From Shape"] = MLHelpers::JsonReflection::serializeObject( xfFromShape );
                        const auto& range = attachment->getAvailabilityRange();
                        currentAttachment["Stage Start"] = range.stageStart;
                        currentAttachment["Stage End"] = std::min( stagesCount, range.stageEnd );
                        auto volumeMod = attachment->getVolumeModificationType();
                        if ( volumeMod == DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION )
                        {
                            currentAttachment["Volume Modification Type"] = "No volume modification";
                        }
                        else if ( volumeMod == DataModel::Attachment::VolumeModificationType::VOLUME_ADD )
                        {
                            currentAttachment["Volume Modification Type"] = "Additive";
                        }
                        else if ( volumeMod == DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT )
                        {
                            currentAttachment["Volume Modification Type"] = "Subtractive";
                        }
                        else
                        {
                            const std::string error = std::string( "Unknown Volume Modification Type" );
                            MLHelpers::fatalError( error );
                        }
                        auto connectionType = attachmentConnectionType( *attachment );
                        if ( auto connectionTypeName = DataModel::Attachment::connectionTypeToString( connectionType ) )
                            currentAttachment["Connection type"] = connectionTypeName.value();
                        else
                            Logs::error( "{}", connectionTypeName.error() );
                    }
                }
            }
        }
        else
        {
            const std::string error = std::string( "Unknown Tooth Chart Status" );
            MLHelpers::fatalError( error );
        }
    }
}

std::pair<int, int> findStartStopStage( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    int startMovingStage = -1;
    int stopMovingStage = -1;
    auto stages = tooth->getStages();
    auto& initialXf = stages.getInitialXf();
    auto& finalXf = stages.getFinalXf();
    bool hasMovement = initialXf != finalXf;
    if ( !hasMovement )
    {
        hasMovement = std::any_of(
            stages.begin(), stages.end(), [&initialXf]( const auto& stage ) { return stage.second.xf != initialXf; } );
    }
    int prevStage = 0;
    auto prevStageXf = initialXf;
    if ( hasMovement )
        for ( const auto& stage : stages )
        {
            auto currentXf = stage.second.xf;
            if ( currentXf != initialXf )
            {
                if ( startMovingStage == -1 )
                {
                    startMovingStage = prevStage;
                }
            }
            if ( currentXf == finalXf && prevStageXf != finalXf )
            {
                stopMovingStage = stage.first;
            }
            prevStage = stage.first;
            prevStageXf = currentXf;
        }
    // Fix for cases like it was in SI-3001, when final transform differs from last stage transform
    if ( hasMovement )
        if ( startMovingStage != -1 && stopMovingStage == -1 )
        {
            Logs::error(
                "Inconsistent data, tooth FDI = {}. The last moving stage transform and final transform do not match",
                tooth->getToothID().fdi() );
            for ( const auto& stage : stages )
                stopMovingStage = stage.first;
        }
    return { startMovingStage, stopMovingStage };
}

void jsonAlignersSpecification( const std::shared_ptr<DataModel::JawPair>& jawPair, Json::Value& jsonValue )
{
    auto& alignersRoot = jsonValue["AlignersSpecificationSection"];
    int count = 0;
    auto teeth = DataModel::getTeeth( jawPair );
    for ( const auto& toothId : DentalBitset::Presets::allTeeth() )
    {
        auto& element = alignersRoot[count++];
        int toothIdFdi = toothId.fdi();
        element["FDI"] = toothIdFdi;
        const ToothChartStatus status = DataModel::getToothStatus( jawPair, toothId );
        if ( status == ToothChartStatus::Extracted )
        {
            element["status"] = "Extracted";
            if ( const auto extractionStage = DataModel::getToothExtractionStage( jawPair, toothId ) )
                element["extractedOnStage"] = extractionStage.value();
        }
        else if ( status == ToothChartStatus::NotExist )
        {
            element["status"] = i18n::l10n( "NotExist" );
        }
        else if ( status == ToothChartStatus::Locked )
        {
            element["status"] = i18n::l10n( "Locked" );
        }
        else if ( status == ToothChartStatus::LockedFinPos || status == ToothChartStatus::Exist )
        {
            element["status"] = i18n::l10n( "Normal" );
            if ( const auto& tooth = teeth[toothId] )
            {
                auto [startMovingStage, stopMovingStage] = findStartStopStage( tooth );
                if ( startMovingStage == -1 && stopMovingStage == -1 )
                {
                    element["Start Moving Stage"] = "None";
                    element["Stop Moving Stage"] = "None";
                }
                else if ( startMovingStage != -1 && stopMovingStage != -1 )
                {
                    element["Start Moving Stage"] = startMovingStage;
                    element["Stop Moving Stage"] = stopMovingStage;
                }
                else
                {
                    const std::string error = std::string( "Failed to detect Start/Stop moving stage" );
                    Logs::error( "{}", error );
                }
            }
        }
        else
        {
            const std::string error = std::string( "Unknown Tooth Chart Status" );
            MLHelpers::fatalError( error );
        }
    }
}

Json::Value buildSummaryJson( const PersonalFields personalFields )
{
    Json::Value jsonValue;
    if ( !DataModel::isCaseOpened() )
        return jsonValue;

    jsonHeader( jsonValue, personalFields );

    for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
    {
        const auto& jawPair = DataModel::getJawPair( index );
        auto& jsonValueRevision = jsonValue["Setups"][index];
        const auto& parent = DataModel::getJawPairByUid( jawPair->getParentJawPairUid() );

        const auto stagesCount = sGetStagesCount( jawPair );

        jsonValueRevision["Maxillary aligners number"] = stagesCount.first;
        jsonValueRevision["Mandibular aligners number"] = stagesCount.second;
        jsonValueRevision["Name"] = jawPair->getRevisionName();
        jsonValueRevision["Uid"] = jawPair->getUid();
        jsonValueRevision["Main"] = DataModel::isMainJawPair( jawPair );
        jsonValueRevision["Parent"] = parent ? parent->getRevisionName() : "";
        // uid as revision keeps it: parent may be missing here (viewer preview, deleted revision)
        jsonValueRevision["ParentUid"] = jawPair->getParentJawPairUid();
        jsonValueRevision["Status"] = MLHelpers::JsonReflection::serializeObject( jawPair->getRevisionStatus() );
        // ISO-8601 in UTC; a case saved before times became UTC carries a local one, which is converted
        jsonValueRevision["CreatedAt"] = Utils::Strings::toIso8601Utc( jawPair->getTimeCreated() );
        jsonTreatmentSummary( jawPair, jsonValueRevision );
        jsonSeparationSchema( jawPair, jsonValueRevision );
        jsonAttachmentsSpecification( jawPair, jsonValueRevision );
        jsonAlignersSpecification( jawPair, jsonValueRevision );
    }

    if ( personalFields == PersonalFields::Included )
        jsonValue["DoctorsComments"] = DataModel::Case::instance().getCaseMetadata().comment;
    return jsonValue;
}

bool saveJson( std::filesystem::path filename )
{
    if ( !DataModel::isCaseOpened() )
        return false;

    filename.replace_extension( ".json" );
    const Json::Value jsonValue = buildSummaryJson( PersonalFields::Included );
    if ( !Utils::FileIO::saveUTF8JsonToFile( jsonValue, filename ) )
    {
        Logs::error( "Failed to save {}", PathUtils::pathToString( filename ) );
        return false;
    }
    return true;
}

bool saveJsonIfApplicable( const std::filesystem::path& filePath, bool* jsonFileSaved )
{
    if ( jsonFileSaved )
    {
        *jsonFileSaved = false;
    }
    if ( filePath.empty() )
    {
        return false;
    }
    if ( DataModel::getActiveJawPair()->getCaseType() != Utils::CaseType::Veneer )
    {
        bool saved = saveJson( filePath );
        if ( jsonFileSaved )
        {
            *jsonFileSaved = saved;
        }
        return saved;
    }
    return true; // SP:: true as far as json summary is not applicable for veneer
}

const std::string& getSummaryCaseId()
{
    return DataModel::isCaseOpenedFromCMS() ? DataModel::Case::instance().getCloudCMSId()
                                            : DataModel::Case::instance().getCaseName();
}

std::filesystem::path getSummaryJsonFileNameWithExtension()
{
    std::filesystem::path fileName( fmt::format( "case_summary_info_{}.json", getSummaryCaseId() ) );
    return fileName;
}

} // namespace CaseSummaryJson
