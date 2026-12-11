// Desktop only: wasm has no command line to ask for a run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

// Scenario: a case from two scans or from CMS, steps of technical.Workflow.FastForward.Enabled that run on their own,
// up to and including step of stop_after if given - result into a folder and, if asked, to CMS. A stop_after step
// run cannot reach fails it before any work.

namespace SmileInspectorApp
{

namespace
{

class FastForwardScenario : public IConsoleScenario
{
public:
    std::string name() const override { return "fast-forward"; }

    MR::Expected<void> validate( const ConsoleScenarioParams& params ) const override
    {
        return validateCaseParams( name(), params, {} );
    }

    // keeps away from CMS unless asked
    void run( ConsoleScenarioContext& ctx ) override { runFastForwardScenario( ctx, ctx.params().stopAfter, {} ); }
};

} // namespace

REGISTER_CONSOLE_SCENARIO( FastForwardScenario )

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
