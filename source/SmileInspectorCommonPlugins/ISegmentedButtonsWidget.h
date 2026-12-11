#pragma once
#include "exports.h"

#include "IButtonsWidget.h"

class ISegmentedButtonsWidget : public IButtonsWidget
{
public:
    ISegmentedButtonsWidget(
        const std::string& name, const ButtonsWidgetParams& params, const IButtonsWidget* parent = nullptr,
        const std::string& style = "WidgetBaseStyle" )
      : IButtonsWidget( name, params, parent, style )
    {}
    virtual ~ISegmentedButtonsWidget() = 0;

    COREPLUGINS_API virtual float getHeight() const override;
    COREPLUGINS_API virtual float getWidth() const override;
    COREPLUGINS_API virtual void draw() override;
protected:
    COREPLUGINS_API virtual void drawButton_( const ButtonData& button ) const override;
};

inline ISegmentedButtonsWidget::~ISegmentedButtonsWidget() = default;
