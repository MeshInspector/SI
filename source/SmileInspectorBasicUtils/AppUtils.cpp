#include "AppUtils.h"

#include "AnimationWidget.h"

namespace AppUtils
{

int getCurrentStage()
{
    if ( const auto widget = AnimationWidget::instance() )
    {
        if ( widget->isAnimatingActive() )
            return widget->getStage();
    }
    return DataModel::getActiveStageIndex();
}

} // namespace AppUtils
