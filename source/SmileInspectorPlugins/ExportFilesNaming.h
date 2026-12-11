#pragma once
#include "exports.h"

#include "DataModel/StageAndJaw.h"
#include "DataModel/ToothId.h"

#include <vector>

namespace DataModel
{
class JawPair;
} // namespace DataModel

namespace CaseExport
{

// Formats offered in Export -> Advanced, from the application config.
const std::vector<std::string>& getExportModelPossibleExtensions();
// The format the exported models are named with: the remembered user choice, or the application default.
std::string getExportModelExtension();
// Remembers the user choice in the user config.
void setExportModelExtension( const std::string& extension );

// Whether the template places the content type itself, without a format; one that does not gets "_${ContentType}" at
// the end.
SMILEINSPECTORPLUGINS_API bool hasContentTypePlaceholder( const std::string& prefixTemplate );

SMILEINSPECTORPLUGINS_API std::string makePrintableModelExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair );
std::string makePrintableMatrixExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair );
SMILEINSPECTORPLUGINS_API std::string makeAlignerExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair );
SMILEINSPECTORPLUGINS_API std::string makeTrimlineExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& extension );
std::string makeTrimlinePointsWithNormalsExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& extension );
std::string makeFillerExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& name );
std::string makeAttachmentExportFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const std::string& name, const int index );
std::string makeExportToothFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid );
std::string makeExportGingivaFileName(
    const std::string& prefixTemplate, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::JawPair>& jawPair );
std::string makeCaseJsonExportFileName();
// CaseSummary_<caseId>.html, the id of CaseSummaryJson::getSummaryCaseId
SMILEINSPECTORPLUGINS_API std::string makeCaseSummaryHtmlExportFileName( const std::string& caseId );

} // namespace CaseExport
