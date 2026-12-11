#include "ProgressBarStages.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRProgressBar.h"

ProgressBarStages::~ProgressBarStages()
{
    MR::ProgressBar::resetTaskName();
}

OnProgressStage ProgressBarStages::onStage()
{
    return [this]( const ProgressStage& stage )
    {
        if ( stage.name )
            MR::ProgressBar::forceSetTaskName( s_tr( stage.name ) );
        cancelable_ = stage.cancelable;
        // MR::ProgressBar shows Cancel by which of its callbacks was called last, so it is told at once
        const float p = lastProgress_;
        if ( stage.cancelable )
            MR::ProgressBar::callBackSetProgress( p );
        else
            MR::ProgressBar::simpleCallBackSetProgress( p );
    };
}

MR::ProgressCallback ProgressBarStages::progress()
{
    return [this]( const float p )
    {
        lastProgress_ = p;
        return cancelable_ ? MR::ProgressBar::callBackSetProgress( p )
                           : MR::ProgressBar::simpleCallBackSetProgress( p );
    };
}
