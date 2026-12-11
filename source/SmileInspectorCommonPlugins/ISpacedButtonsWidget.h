#pragma once
#include "exports.h"

#include "IButtonsWidget.h"

class ISpacedButtonsWidget : public IButtonsWidget
{
public:
    ISpacedButtonsWidget(
        const std::string& name, const ButtonsWidgetParams& params, const IButtonsWidget* parent = nullptr,
        const std::string& style = "WidgetBaseStyle" )
      : IButtonsWidget( name, params, parent, style )
    {}

    virtual ~ISpacedButtonsWidget() = 0;

    COREPLUGINS_API virtual float getHeight() const override;
    COREPLUGINS_API virtual float getWidth() const override;
    COREPLUGINS_API virtual void draw() override;
protected:
    COREPLUGINS_API virtual void drawButton_( const ButtonData& buttonData ) const override;
};

inline ISpacedButtonsWidget::~ISpacedButtonsWidget() = default;
