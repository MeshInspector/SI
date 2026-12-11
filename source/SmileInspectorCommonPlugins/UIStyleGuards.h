#pragma once
#include "UIStyleManager.h"
#include "UIUtils.h"

namespace HelpersUI
{

// Simple holder which can handle load/in/out sequence correctly
class WithStyle
{
public:
    // in case if styleName is empty, do nothing
    COREPLUGINS_API WithStyle( const std::string& styleName )
    {
        if ( !styleName.empty() )
            style_ = HelpersUI::StyleManager::instance().getStyle( styleName );
        if ( style_ )
            style_->in();
    }
    COREPLUGINS_API ~WithStyle()
    {
        if ( style_ )
            style_->out();
    }
    COREPLUGINS_API std::shared_ptr<Style> style() const { return style_; }
private:
    std::shared_ptr<Style> style_;
};

} // namespace HelpersUI
