#pragma once
#include "exports.h"

#include "DataModelUtils/ProgressStages.h"

#include "MRMesh/MRProgressCallback.h"

#include <atomic>

// Feeds a ...Sync operation into the progress dialog ordered around it - a single task of MR::ProgressBar, since
// nextTask would split the bar evenly between stages: the stage goes into the title, and Cancel is shown only
// while the stage allows it. Lives in the task of the dialog, for as long as the operation runs.
class ProgressBarStages
{
public:
    ProgressBarStages() = default;
    // the stage name set here would stay in the title of the next dialog otherwise
    COREPLUGINS_API ~ProgressBarStages();
    ProgressBarStages( const ProgressBarStages& ) = delete;
    ProgressBarStages& operator=( const ProgressBarStages& ) = delete;

    COREPLUGINS_API OnProgressStage onStage();
    COREPLUGINS_API MR::ProgressCallback progress();
private:
    std::atomic_bool cancelable_ = true;
    std::atomic<float> lastProgress_ = 0.f;
};
