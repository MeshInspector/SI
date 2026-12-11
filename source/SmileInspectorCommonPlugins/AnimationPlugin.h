#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

#include "SmileInspectorBasicUtils/AnimationWidget.h"

class AnimationPlugin : public SmileBasePlugin
{
public:
    AnimationPlugin();
    virtual ~AnimationPlugin() noexcept;

    COREPLUGINS_API static AnimationPlugin* instance();

    virtual bool blocking() const override { return false; }

    COREPLUGINS_API void start();
    //    void pause();
    COREPLUGINS_API void stop();

    // true if playing or pos is not on active stage
    COREPLUGINS_API bool isAnimatingActive() const;
    COREPLUGINS_API bool isPlaying() const;

    COREPLUGINS_API float getPos() const;
    COREPLUGINS_API void setPos( float pos );

    COREPLUGINS_API std::pair<float, float> range() const;
private:
    virtual std::string disableReason_() const override;
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    AnimationWidget* animationWidget_ = nullptr;
    bool needUpdate_ = false;
    boost::signals2::scoped_connection dataConnection_;
};
