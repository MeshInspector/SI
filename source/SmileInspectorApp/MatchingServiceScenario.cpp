// Desktop only: wasm has no command line to ask for a run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

// Scenario: fast-forward to MatchTeeth, with case created in CMS and result going there unless task says otherwise
// (create_cms_case, upload_result): it is what a service calls this scenario for. Result kept out of CMS goes into
// output_directory instead.

namespace SmileInspectorApp
{

namespace
{

// what scenario does where task says nothing; result in CMS is all service takes, folder stays untouched
constexpr ConsoleCaseStorage cStorageByDefault{
    .createCmsCase = true, .uploadResult = true, .copyUploadedToFolder = false };

class MatchingServiceScenario : public IConsoleScenario
{
public:
    std::string name() const override { return "matching-service"; }

    MR::Expected<void> validate( const ConsoleScenarioParams& params ) const override
    {
        if ( params.stopAfter && *params.stopAfter != WorkflowType::MatchTeeth )
            return MR::unexpected( name() + " stops after MatchTeeth: for another step run fast-forward." );
        return validateCaseParams( name(), params, cStorageByDefault );
    }

    void run( ConsoleScenarioContext& ctx ) override
    {
        runFastForwardScenario( ctx, WorkflowType::MatchTeeth, cStorageByDefault );
    }
};

} // namespace

REGISTER_CONSOLE_SCENARIO( MatchingServiceScenario )

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
