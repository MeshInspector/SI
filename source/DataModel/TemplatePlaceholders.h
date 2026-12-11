#pragma once
#include "exports.h"

#include "StageAndJaw.h"

#include <string>
#include <unordered_map>

namespace DataModel
{

// The values a text template of the open case takes - engravings, labels, file names - by the name written in it as
// ${Name}, one set for all of them: CaseName (CaseId, CaseID), CaseCode, ExternalId (ExternalID), PatientFirstName,
// PatientLastName, PatientName, PatientInitials, Stage, MaxStage, Jaw, JawLetter. Stage and MaxStage are plain numbers
// and Jaw is the word ("Upper"); a template that wrote them otherwise keeps doing so by putting its own over these. A
// format is the template's own business: ${Stage:02}, ${PatientName:digits:-5}, ${PatientLastName:nospaces:+3}
// (Utils::Strings::replacePlaceholders)
DATAMODEL_API std::unordered_map<std::string, std::string> templatePlaceholders( const StageAndJaw& stageAndJaw );

// What log gets of a text made of `textTemplate`: the text - or the template as it is written, when it names who
// patient is by ${PatientName}, ${PatientFirstName}, ${PatientLastName} or ${ExternalId}, so that neither reaches log
// (SI-4564). Initials tell too little to count
DATAMODEL_API std::string templateTextForLog( const std::string& textTemplate, const std::string& text );

} // namespace DataModel
