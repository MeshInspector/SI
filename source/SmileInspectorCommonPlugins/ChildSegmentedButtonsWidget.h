#pragma once
#include "exports.h"

#include "ISegmentedButtonsWidget.h"
#include "SmileInspectorPluginsUtils.h"

#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRStatePlugin.h"

class ChildSegmentedButtonsWidget : public MR::ViewerPlugin, public ISegmentedButtonsWidget
{
public:
    ChildSegmentedButtonsWidget(
        const std::string& name, const ButtonsWidgetParams& params, const IButtonsWidget* parent )
      : MR::ViewerPlugin(), ISegmentedButtonsWidget( name, params, parent )
    {}

    virtual ~ChildSegmentedButtonsWidget() = default;

    // TODO: maybe move local class OpenCloseButton here
};
