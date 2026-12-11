#include "TemplatePlaceholders.h"

#include "Case.h"
#include "StageController.h"

namespace
{

// Of what templatePlaceholders gives: name of patient and id of patient in system of clinic
constexpr std::array<std::string_view, 5> cPatientPlaceholders = {
    "ExternalId", "ExternalID", "PatientFirstName", "PatientLastName", "PatientName" };

// Whether `textTemplate` has ${name} or ${name:format}
bool sHasPlaceholder( const std::string_view textTemplate, const std::string_view name )
{
    const std::string opening = "${" + std::string( name );
    for ( size_t pos = textTemplate.find( opening ); pos != std::string_view::npos;
          pos = textTemplate.find( opening, pos + 1 ) )
    {
        const size_t after = pos + opening.size();
        // ${PatientNameOfOther} is another placeholder
        if ( after < textTemplate.size() && ( textTemplate[after] == '}' || textTemplate[after] == ':' ) )
            return true;
    }
    return false;
}

} // namespace

namespace DataModel
{

std::unordered_map<std::string, std::string> templatePlaceholders( const StageAndJaw& stageAndJaw )
{
    const auto& theCase = Case::instance();
    const auto& firstName = theCase.getPatientFirstName();
    const auto& lastName = theCase.getPatientLastName();
    const std::string patientName =
        firstName.empty() || lastName.empty() ? firstName + lastName : firstName + " " + lastName;
    return {
        { "CaseName", theCase.getCaseName() },
        { "CaseId", theCase.getCaseName() }, // the old name of CaseName, still in templates
        { "CaseID", theCase.getCaseName() },
        { "CaseCode", theCase.getCloudCMSId() },
        { "ExternalId", theCase.getExternalId() },
        { "ExternalID", theCase.getExternalId() },
        { "PatientFirstName", firstName },
        { "PatientLastName", lastName },
        { "PatientName", patientName },
        { "PatientInitials", theCase.getPatientInitials() },
        { "Stage", std::to_string( stageAndJaw.stageIndex ) },
        { "MaxStage", std::to_string( StageController::instance().getFinal().index ) },
        { "Jaw", ::toString( stageAndJaw.jawType ) },
        { "JawLetter", ::toLetter( stageAndJaw.jawType ) } };
}

std::string templateTextForLog( const std::string& textTemplate, const std::string& text )
{
    const bool namesPatient = std::any_of(
        cPatientPlaceholders.begin(), cPatientPlaceholders.end(),
        [&textTemplate]( const std::string_view name ) { return sHasPlaceholder( textTemplate, name ); } );
    return namesPatient ? textTemplate : text;
}

} // namespace DataModel
