#include "RevisionsUtils.h"

#include "Application.h"
#include "CaseManagementRevisions.h"
#include "DataModelCheckers.h"
#include "i18n.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/ToothStagesUtils.h"

#include "Utils/FileIO.h"
#include "Utils/StringUtils.h"

namespace DataModel
{

GeneratedRevision generateRevisionName( const std::vector<std::shared_ptr<DataModel::JawPair>>& jawPairs )
{
    size_t numMaxRev = 0;
    const std::string& prefix = getRevisionNamePrefix();
    for ( const auto& jawPair : jawPairs )
    {
        const auto& revisionName = jawPair->getRevisionName();
        if ( revisionName.starts_with( prefix ) )
        {
            const auto posStart = prefix.length();
            const auto numStr = revisionName.substr( posStart );
            const auto numRev = atoi( numStr.c_str() );
            if ( numRev > numMaxRev )
                numMaxRev = numRev;
        }
    }
    ++numMaxRev;
    if ( numMaxRev <= jawPairs.size() )
        numMaxRev = jawPairs.size() + 1;

    return { fmt::format( "{}{}", prefix, numMaxRev ), jawPairs[jawPairs.size() - 1] };
}

GeneratedRevision generateRevisionNameByParent( const std::shared_ptr<DataModel::JawPair>& jawPairParent )
{
    std::shared_ptr<DataModel::JawPair> insertAfter = jawPairParent;
    const auto prefix = jawPairParent->getRevisionName();
    int version = 1;
    while ( true )
    {
        const auto name = fmt::format( "{}.{}", prefix, version );
        auto revision = DataModel::getJawPairByRevisionName( name );
        if ( !revision )
            return { name, insertAfter };
        insertAfter = revision;
        ++version;
    }
    return { {}, insertAfter };
}

std::shared_ptr<DataModel::JawPair> getParentJawPair( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return DataModel::getJawPairByUid( jawPair ? jawPair->getParentJawPairUid() : std::string{} );
}

MR::Expected<std::shared_ptr<DataModel::JawPair>> cloneRevisionByParentUid(
    const std::string& parentUid, const std::string& newName, const bool clearStaging )
{
    const auto parent = DataModel::getJawPairByUid( parentUid );
    if ( !parent )
    {
        Logs::error( "Clone revision: no revision with uid {}", parentUid );
        return MR::unexpected( s_tr( "The setup to clone was not found in the case." ) );
    }

    // place always follows application's rule (viewer: beside parent, else: at end), given name or not
    const auto generated = Application::isDoctorViewer()
        ? generateRevisionNameByParent( parent )
        : generateRevisionName( DataModel::Case::instance().getJawPairs() );
    const auto& insertAfter = generated.second;
    auto name = newName;
    if ( name.empty() )
        name = generated.first;
    else if ( DataModel::getJawPairByRevisionName( name ) )
    {
        Logs::error( "Clone revision: the name {} is taken", name );
        return MR::unexpected( fmt::format( f_tr( "A setup named '{}' is in the case already." ), name ) );
    }

    const auto clone = DataModel::Case::instance().cloneAndInsertJawPair( parent, name, insertAfter );
    if ( !clone )
    {
        Logs::error( "Clone revision: cloning {} gave nothing", parentUid );
        return MR::unexpected( s_tr( "The setup could not be cloned." ) );
    }

    if ( clearStaging )
        DataModel::resetTeethStages( clone, DataModel::getTeethIds( clone, JawType::Unknown ), false );
    clone->lockRevision( Application::isDoctorViewer() );

    Logs::info( "Revision {} cloned from {} as {}", clone->getUid(), parentUid, name );
    return clone;
}

MR::Expected<void> saveRevisionsInfoJson( const std::filesystem::path& filePath )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return MR::unexpected( checkCaseOpened.error() );

    Json::Value jsonValue;
    for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
    {
        const auto& jawPair = DataModel::getJawPair( index );
        auto& jsonValueRevision = jsonValue["Setups"][index];
        jsonValueRevision["Name"] = jawPair->getRevisionName();
        jsonValueRevision["Uid"] = jawPair->getUid();
        jsonValueRevision["Status"] = MLHelpers::JsonReflection::serializeObject( jawPair->getRevisionStatus() );
        jsonValueRevision["Main"] = DataModel::Case::instance().getMainJawPairUid() == jawPair->getUid();
        const auto& parent = DataModel::getJawPairByUid( jawPair->getParentJawPairUid() );
        jsonValueRevision["Parent"] = parent ? parent->getRevisionName() : "";
        // uid as revision keeps it: parent may be missing here (viewer preview, deleted revision)
        jsonValueRevision["ParentUid"] = jawPair->getParentJawPairUid();
        // ISO-8601 in UTC; a case saved before times became UTC carries a local one, which is converted
        jsonValueRevision["CreatedAt"] = Utils::Strings::toIso8601Utc( jawPair->getTimeCreated() );
    }

    if ( !Utils::FileIO::saveUTF8JsonToFile( jsonValue, filePath ) )
    {
        return MR::unexpected( fmt::format( "Failed to save {}", PathUtils::pathToString( filePath ) ) );
    }
    return {};
}

MR::Expected<void> loadRevisionsInfoJson( const CaseManagement::RevisionSummaryInfo& revisionsSummaryJson )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return MR::unexpected( checkCaseOpened.error() );

    if ( revisionsSummaryJson.json["Setups"].empty() )
        return MR::unexpected( "Invalid revisions summary info file format." );

    std::vector<RevisionInfo> results;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        results, revisionsSummaryJson.json["Setups"] );

    for ( const auto& revisionInfo : results )
    {
        const auto jawPair = DataModel::getJawPairByUid( revisionInfo.uid );
        if ( jawPair )
        {
            jawPair->setRevisionStatus( revisionInfo.status );
            if ( revisionInfo.main )
                DataModel::Case::instance().setMainJawPairUid( jawPair->getUid() );
        }
    }

    DataModel::Case::instance().setRevisionsStatusTimeUpdated( revisionsSummaryJson.updatedAt );
    return {};
}

} // namespace DataModel
