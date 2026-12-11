#pragma once
#include "exports.h"

#include "ChildSegmentedButtonsWidget.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRStatePlugin.h"

class PredefinedViewWidget : public ChildSegmentedButtonsWidget
{
public:
    class OpenCloseButton : public MR::StatePlugin
    {
    public:
        COREPLUGINS_API OpenCloseButton();
        COREPLUGINS_API virtual ~OpenCloseButton();

        static OpenCloseButton* instance();

        virtual bool blocking() const override { return false; }
    };

    COREPLUGINS_API PredefinedViewWidget( const ButtonsWidgetParams& params, const IButtonsWidget* parent );
    virtual ~PredefinedViewWidget() = default;
    COREPLUGINS_API virtual void init( MR::Viewer* viewer_ ) override;

    COREPLUGINS_API virtual void draw() override;
};

class PredefinedViewPresetMenuItem : public MR::RibbonMenuItem
{
public:
    enum class Type
    {
        Back,
        ChinUp,
        Top,
        Right,
        Front,
        Left,
        Bottom,
        Count
    };

    static constexpr const char* sGetViewTypeName( PredefinedViewPresetMenuItem::Type type )
    {
        constexpr std::array<const char*, size_t( PredefinedViewPresetMenuItem::Type::Count )> names = {
            "Back", "ChinUp", "Top", "Right", "Front", "Left", "Bottom" };
        return names[int( type )];
    }

    PredefinedViewPresetMenuItem( Type type );
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool action() override;
private:
    Type type_;
};
