#pragma once
#include "exports.h"

#include "ChildSegmentedButtonsWidget.h"

// TODO: VisibilityWidget as well??
// A widget that can collapse/expand grid of buttons
template <const char* PluginName>
class CollapsingButtonsWidget : public ChildSegmentedButtonsWidget
{
public:
    class OpenCloseButton : public MR::StatePlugin
    {
    public:
        OpenCloseButton() : PluginParent( PluginName ) { instancePtr() = this; }
        virtual ~OpenCloseButton() { instancePtr() = nullptr; }
        static OpenCloseButton* instance() { return instancePtr(); }

        virtual bool blocking() const override { return false; }
    private:
        static COREPLUGINS_API OpenCloseButton*& instancePtr();
    };

    CollapsingButtonsWidget( const ButtonsWidgetParams& params, const IButtonsWidget* parent )
      : ChildSegmentedButtonsWidget( std::string( PluginName ) + " Expand", params, parent )
    {}
    virtual ~CollapsingButtonsWidget() = default;

    // Add buttons in a grid layout
    COREPLUGINS_API virtual void init( MR::Viewer* viewer_ ) override;

    virtual void draw() override
    {
        if ( const auto openCloseButton = OpenCloseButton::instance(); openCloseButton->isActive() )
        {
            ChildSegmentedButtonsWidget::draw();
        }
    }
};
