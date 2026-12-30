#include "CaseValidation.h"

#include "AttachmentsCorrectness.h"
#include "DataModelCheckers.h"

#include "DataModel/DataModelUtils.h"

#include "Geometry/MeshGeometryUtils.h"

namespace
{

using Checkers = std::map<WorkflowType, std::vector<CaseValidation::Checker>>;
std::map<Utils::CaseType, Checkers> caseCheckers;
std::set<std::pair<Utils::CaseType, WorkflowType>> checkersBuiltFor;
std::mutex mutex;

void registerChecker( const Utils::CaseType caseType, const WorkflowType workFlowType, CaseValidation::Checker checker )
{
    // A blocking checker refuses to let the data live, so it has to be able to delete it.
    assert( checker.severity != CaseValidation::Checker::Severity::Blocking || checker.reset );
    assert( !checker.name.empty() );

    caseCheckers[caseType][workFlowType].push_back( checker );
}

CaseValidation::Checker getTrimLineChecker( const JawType jawType )
{
    CaseValidation::Checker checker;
    checker.name = fmt::format( "{} jaw trim line", toString( jawType ) );
    checker.check = [jawType]( const std::shared_ptr<DataModel::JawPair>& jawPair )
    {
        return CaseValidation::checkTrimline( jawPair, jawType );
    };
    checker.reset = [jawType]( const std::shared_ptr<DataModel::JawPair>& jawPair )
    {
        if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            CaseValidation::deleteTrimLineAndRelationObjects( jawPair, jawType );
        }
    };
    return checker;
}

CaseValidation::Checker getVeneerSegmentationChecker( const JawType jawType )
{
    CaseValidation::Checker checker;
    checker.name = fmt::format( "{} jaw crowns for veneers", toString( jawType ) );
    checker.check = [jawType]( const std::shared_ptr<DataModel::JawPair>& jawPair ) -> MR::Expected<void>
    {
        if ( DataModel::getCrowns( jawPair, jawType ).empty() )
            return {};
        return DataModel::checkCrownsForGeneratingVeneers( jawPair, jawType );
    };
    checker.reset = [jawType]( const std::shared_ptr<DataModel::JawPair>& jawPair )
    {
        if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            CaseValidation::deleteCrownsAndRelationObjects( jawPair, jawType );
        }
    };
    return checker;
}

MR::Expected<void> checkAttachments( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    AttachmentsCorrectness::CheckSettings settings = AttachmentsCorrectness::checkSettingsFromConfig();
    settings.checkAllStages = true; // an export is checked over the whole plan, whatever the dialog shows
    const std::vector<AttachmentsCorrectness::Problem> problems = AttachmentsCorrectness::check( jawPair, settings );
    if ( problems.empty() )
        return {};

    std::string message;
    for ( const auto& line : AttachmentsCorrectness::problemLines( problems ) )
    {
        if ( !message.empty() )
            message += "\n";
        message += line;
    }
    return MR::unexpected( message );
}

CaseValidation::Checker getAttachmentsChecker()
{
    CaseValidation::Checker checker;
    checker.severity = CaseValidation::Checker::Severity::Warning;
    checker.name = "Attachments";
    checker.check = checkAttachments;
    return checker;
}

} // namespace

namespace CaseValidation
{

MR::Expected<void> checkTrimline(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline, const JawType jawType )
{
    if ( trimline.empty() )
        return {};

    const auto error = GeometryUtils::polylineIsGoodForCutMesh( mesh, trimline );
    if ( !error.empty() )
        return MR::unexpected(
            jawType == JawType::Unknown ? error : fmt::format( "{} jaw: {}", toString( jawType ), error ) );
    return {};
}

MR::Expected<void> checkTrimline( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
    {
        return checkTrimline( *jawScan->meshPtr(), jawScan->getTrimLine(), jawType );
    }
    return {};
}

void deleteCrownsAndRelationObjectsForFacialOcclusalSetup(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    deleteCrownsAndRelationObjects( jawPair, jawType );
    if ( const auto jaw = getJaw( jawPair, jawType ) )
    {
        jaw->resetXf();
        // setting the directions anew takes the pair back to before the articulation, whether its xf was
        // undone just now or had been baked into the scan and stays there
        jaw->resetArticulation();
    }
    if ( const auto jawScan = getJawScan( jawPair, jawType ) )
    {
        jawScan->resetDentalData();
        jawScan->resetXf();
    }
}

void deleteCrownsAndRelationObjects( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    DataModel::removeCrownsTree( jawPair, jawType );
    DataModel::removeGingivaScan( jawPair, jawType );
    DataModel::removeGingiva( jawPair, jawType );
    DataModel::removeTeethTree( jawPair, jawType );
    DataModel::removePonticsTree( jawPair, jawType );
    DataModel::removeVeneer( jawPair, jawType );
    DataModel::removeVeneerUnitsTree( jawPair, jawType );
    DataModel::removeArch( jawPair, jawType );
    DataModel::removeVeneerMinimumThickness( jawPair, jawType );
    DataModel::removeStages( jawPair, jawType );
    DataModel::initStageController( jawPair );
    deleteTrimLineAndRelationObjects( jawPair, jawType );
}

MR::Expected<void> addTrimLine(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, std::vector<MR::MeshTriPoint>&& trimLine,
    const bool checkTrimLine )
{
    if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
    {
        if ( jawScan->getTrimLine() == trimLine )
            return {}; // do nothing

        if ( checkTrimLine )
        {
            if ( const auto check = checkTrimline( *jawScan->meshPtr(), trimLine, jawType ); !check )
                return check;
        }

        jawScan->setTrimLine( std::move( trimLine ) );
        DataModel::removeVeneerMinimumThickness( jawPair, jawType );
    }
    return {};
}

void deleteTrimLineAndRelationObjects( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
    {
        jawScan->setTrimLine( {} );
        DataModel::removeVeneerMinimumThickness( jawPair, jawType );
    }
}

const std::vector<Checker>& getDataModelCheckers( const Utils::CaseType caseType, const WorkflowType workflowType )
{
    std::lock_guard<std::mutex> guard( mutex );

    // Keyed by the pair: the old guard tested caseType alone while the return inserted that same entry.
    if ( checkersBuiltFor.emplace( caseType, workflowType ).second )
    {
        if ( caseType == Utils::CaseType::Veneer )
        {
            if ( workflowType == WorkflowType::Segmentation )
            {
                registerChecker(
                    Utils::CaseType::Veneer, workflowType, getVeneerSegmentationChecker( JawType::Upper ) );
                registerChecker(
                    Utils::CaseType::Veneer, workflowType, getVeneerSegmentationChecker( JawType::Lower ) );
            }
            else if ( workflowType == WorkflowType::VeneerTrimLine )
            {
                registerChecker( Utils::CaseType::Veneer, workflowType, getTrimLineChecker( JawType::Upper ) );
                registerChecker( Utils::CaseType::Veneer, workflowType, getTrimLineChecker( JawType::Lower ) );
            }
        }
        else if ( caseType == Utils::CaseType::Orthodontical )
        {
            if ( workflowType == WorkflowType::Attachments || workflowType == WorkflowType::Staging )
                registerChecker( caseType, workflowType, getAttachmentsChecker() );
        }
    }
    return caseCheckers[caseType][workflowType];
}

namespace
{

// Checker of every step of case type, whatever technical.Workflow.Path gives Next, each once: one of attachments stands
// at both Staging and Attachments
std::vector<std::pair<WorkflowType, Checker>> sCheckersOfCaseType( const Utils::CaseType caseType )
{
    std::vector<std::pair<WorkflowType, Checker>> checkers;
    std::set<std::string> names;
    for ( const auto workflowType : Workflow::getWorkflowSteps( caseType ) )
        for ( const auto& checker : getDataModelCheckers( caseType, workflowType ) )
            if ( checker.check && names.insert( checker.name ).second )
                checkers.emplace_back( workflowType, checker );
    return checkers;
}

} // namespace

CaseValidationResult validateCase( const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const auto& [workflowType, checker] : sCheckersOfCaseType( caseType ) )
        if ( const auto check = checker.check( jawPair ); !check )
            return CaseValidationResult{ workflowType, checker, check.error() };
    return {};
}

std::vector<CaseValidationResult> runEveryChecker(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::vector<CaseValidationResult> checkerOutcomes;
    for ( const auto& [workflowType, checker] : sCheckersOfCaseType( caseType ) )
    {
        auto& checkerOutcome = checkerOutcomes.emplace_back( CaseValidationResult{ workflowType, checker, {} } );
        if ( const auto check = checker.check( jawPair ); !check )
            checkerOutcome.error = check.error();
    }
    return checkerOutcomes;
}

} // namespace CaseValidation
