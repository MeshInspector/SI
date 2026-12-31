#include "SmileInspectorConsoleHelp.h"

namespace SmileInspectorConsole
{

namespace
{

// Keys of task are described on public page only: text here names what runs, never options one by one, so it cannot
// offer what run refuses
constexpr const char* cUsage =
    R"(SmileInspectorConsole - SmileInspector without a window: runs a scenario on cases and stores the result.

Usage:
  SmileInspectorConsole --task <task.json> [-config.<key> <value> ...] [--log-level <level>] [sign-in]

The task says what to run, on which cases and where the result goes. Every key of it, the scenarios, the report and
examples ready to run:
  https://meshinspector.atlassian.net/wiki/external/ZDY1ZjliOGNkOGI2NGU3YThhNDdkNGE2YjAxMDJjMGI

The run of a case of the CMS up to the teeth matching, its result saved into the same case:
  {
    "scenario": "fast-forward",
    "case_id": "<id of the case in the CMS>",
    "stop_after": "MatchTeeth",
    "upload_result": true,
    "charge_export": false,
    "output_status": "report.json",
    "config": {
      "technical.Plugins.Save.SaveExportQualityGingiva": true,
      "technical.Plugins.Save.SerializeMeshFormat": ".ply"
    },
    "metadata": { "caseName": "from the client" }
  }

A case file ("case", "cases_root") or jaw scans ("scan_upper", "scan_lower") go instead of "case_id"; such a case
goes to the CMS with "create_cms_case": true beside "upload_result", or into a folder with "output_directory" instead
of both. Relative paths are taken from the folder of the task.

Scenarios ("scenario"):
  new               a NEW case made of jaw scans, or of a NEW case of the CMS; it keeps its original scans, which
                    reset goes back to, only with "technical.NewCase.keepOriginalScansInCase": true in "config"
  open              imports gingiva, teeth, landmarks and revisions into a case
  reset             drops teeth, setups and the rest; the scans and axes only of a case that kept its original scans
  export-cases      cases into a folder, as they are
  import-cases      case files into the CMS of the account, each as a new case
  save              the ML export of a case
  collisions        interproximal collisions of every stage
  alveolar-stats    alveolar discrepancy at the initial stage
  fast-forward      steps of technical.Workflow.FastForward.Enabled that run on their own, up to stop_after
  matching-service  the same up to MatchTeeth, the result in the CMS

On the command line, beside --task:
  --no-sign-in                       the local configuration, no account: a case of the CMS and a result that goes
                                     to the CMS are refused beside it; "no_sign_in" in a task
  --log-level trace|debug|info|warn|error   default warn; info says what a run did; "log_level" in a task
  -config.<key> <value>              a setting for this run, over the account and the task
  -config.file <AppConfigDiff.json>  a whole file of settings as a layer
  --email <e> --refresh-token <t>    the session to sign in with; without any, the session the application saved
  --accessToken <t>, --service-token <t>
The tokens are never keys of a task: they would lie in a file. Settings of a task are its "config".

Exit codes: 0 done, 1 failed (the configuration of the account did not come included), 2 wrong arguments,
3 sign-in refused or no session; 0xC000013A on Windows when Ctrl+C or closing the window ended it at once.

--run <scenario> and the flags of a scenario (--upper-scan, --stop-after, --case, ...) are the older way, kept for
callers that still pass them; anything new is a key of the task only.
)";

} // namespace

const char* usage()
{
    return cUsage;
}

} // namespace SmileInspectorConsole
