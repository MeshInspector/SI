#pragma once
#include "exports.h"

#include "DataModel/AttachmentCheck.h"

#include <string>

// What the checks of an attachment are called and how they are switched off for one, the same in Place
// Attachments and in the library editor
namespace AttachmentChecksUI
{

COREPLUGINS_API std::string checkLabel( DataModel::AttachmentCheck check );
COREPLUGINS_API std::string checkTooltip( DataModel::AttachmentCheck check );

// "No checks" over a line, then a checkbox per check in list order; true when the user changed one
COREPLUGINS_API bool drawCheckExceptions( DataModel::AttachmentCheckExceptions& exceptions, const char* noChecksLabel );

} // namespace AttachmentChecksUI
