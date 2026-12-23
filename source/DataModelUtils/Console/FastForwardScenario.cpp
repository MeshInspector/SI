// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

#include <magic_enum/magic_enum.hpp>

#include <optional>
#include <string>

// Scenarios of workflow: case from two scans, case file or case of CMS, steps of technical.Workflow.FastForward.Enabled
// that run on their own up to target, result into folder and, if asked, to CMS. Target run cannot reach fails it
// before any work

namespace
{

// fast-forward keeps away from CMS unless asked
constexpr ConsoleTask::ConsoleCaseStorage cFastForwardStorage{};
// matching-service: case created in CMS and result saved there unless task says otherwise; folder stays untouched
constexpr ConsoleTask::ConsoleCaseStorage cMatchingServiceStorage{
    .createCmsCase = true, .uploadResult = true, .copyUploadedToFolder = false };

// Target is stop_after of task, or @p fixedStop scenario always stops after
class WorkflowScenario : public ConsoleTask::IConsoleScenario
{
public:
    WorkflowScenario(
        std::string name, const std::optional<WorkflowType> fixedStop, const ConsoleTask::ConsoleCaseStorage& storage )
      : name_( std::move( name ) ), fixedStop_( fixedStop ), storage_( storage )
    {}

    std::string name() const override { return name_; }

    // case given is continued, NEW case of CMS made of its scans; result may go to CMS
    ConsoleTask::CaseInput caseInput() const override
    {
        return { .count = ConsoleTask::CaseCount::AtMostOne, .writesToCms = true, .buildsNewCase = true };
    }

    bool readsScenarioParams() const override { return true; }

    MR::Expected<void> validate( const ConsoleTask::ConsoleScenarioParams& params ) const override
    {
        if ( fixedStop_ && params.stopAfter && *params.stopAfter != *fixedStop_ )
            return MR::unexpected(
                name_ + " stops after " + std::string( magic_enum::enum_name( *fixedStop_ ) ) +
                ": for another step run fast-forward." );
        return ConsoleTask::validateCaseParams( name_, params, storage_ );
    }

    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        ConsoleTask::runFastForwardScenario( ctx, fixedStop_ ? fixedStop_ : ctx.params().stopAfter, storage_ );
    }
private:
    std::string name_;
    std::optional<WorkflowType> fixedStop_;
    ConsoleTask::ConsoleCaseStorage storage_;
};

} // namespace

namespace ConsoleTask
{

std::unique_ptr<IConsoleScenario> makeFastForwardScenario()
{
    return std::make_unique<WorkflowScenario>( "fast-forward", std::nullopt, cFastForwardStorage );
}

std::unique_ptr<IConsoleScenario> makeMatchingServiceScenario()
{
    return std::make_unique<WorkflowScenario>( "matching-service", WorkflowType::MatchTeeth, cMatchingServiceStorage );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
