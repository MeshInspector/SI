#pragma once

#include "exports.h"

#include "MRViewer/MRSplashWindow.h"

namespace MR
{
class ImGuiImage;
}

class SMILEINSPECTORPLUGINS_CLASS SmileSplashWindow final : public MR::SplashWindow
{
public:
    SMILEINSPECTORPLUGINS_API SmileSplashWindow();
    SMILEINSPECTORPLUGINS_API ~SmileSplashWindow();
private:
    virtual void setup_() const override;
    virtual void postInit_() override;
    virtual void positioning_( float hdpiScale ) override;
    virtual void reloadFont_( float hdpiScale, float pixelRatio ) override;
    virtual bool frame_( float scaling ) override;
    virtual void preDestruct_() override;
private:
    std::shared_ptr<MR::ImGuiImage> splashImage_;
};
