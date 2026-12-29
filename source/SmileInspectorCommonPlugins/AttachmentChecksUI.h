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

// The icon button that opens a checks window, @p size square; its look says whether every check, some or none apply
COREPLUGINS_API bool drawChecksButton(
    const DataModel::AttachmentCheckExceptions& exceptions, const char* id, float size, const std::string& tooltip );

// How many checks an attachment, or a shape, takes part in: none with "No checks", else those not switched off
COREPLUGINS_API int appliedCheckCount( const DataModel::AttachmentCheckExceptions& exceptions );

// The icon of drawChecksButton as a picture, @p size square, with appliedCheckCount after it; true while hovered
COREPLUGINS_API bool drawChecksIconWithCount( const DataModel::AttachmentCheckExceptions& exceptions, float size );

// The checks window, a popup the caller opens with ImGui::OpenPopup( popupId ): the title, the mark with
// @p explanation, the close cross, @p subtitle and a line under them. A true result is closed with endChecksWindow
COREPLUGINS_API bool beginChecksWindow(
    const char* popupId, const std::string& title, const char* explanation, const std::string& subtitle );
COREPLUGINS_API void endChecksWindow();

} // namespace AttachmentChecksUI
