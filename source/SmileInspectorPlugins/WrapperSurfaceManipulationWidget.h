#pragma once

#include "SurfaceManipulationWidget.h"

class WrapperSurfaceManipulationWidget : public MR::MultiListener<
                                             MR::MouseMoveListener, MR::MouseDownListener, MR::MouseUpListener,
                                             MR::KeyDownListener, MR::KeyUpListener> //, MR::PostDrawListener>
{
public:
    WrapperSurfaceManipulationWidget( const MR::SurfaceManipulationWidget::WorkMode mode, const std::string& name );
    virtual ~WrapperSurfaceManipulationWidget();

    const MR::SurfaceManipulationWidget::WorkMode mode() const { return settings_.workMode; }

    const std::string& toolName() const { return toolName_; }
    void drawToolParameters();
    bool isActive() const { return isActive_; }
    bool operationOnMouseUp_( void ) { return false; }
    void setActive( const bool active, const MR::SurfaceManipulationWidget::WorkMode mode );
    void setPickObjectCallback(
        std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback );
    void setDefaultPickObjectCallback();
    const MR::SurfaceManipulationWidget::Settings& getSettings() const;
    void setSettings( MR::SurfaceManipulationWidget::Settings );
    void enableDeviationVisualization( bool enable );
    void setProtectRegion( bool protect );
private:
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;

    virtual bool onKeyDown_( int key, int modifier ) override;
    virtual bool onKeyUp_( int key, int modifier ) override;

    void initSurfaceManipulationWidget_();

    void hideNeighborTeethAndCrowns_( const ToothID toothID );
    void showHiddenTeethAndCrowns_();

    const std::string toolName_;

    std::shared_ptr<SurfaceManipulationWidget> surfaceManipulationWidget_;
    std::shared_ptr<MR::ObjectMesh> currentObj_;
    MR::SurfaceManipulationWidget::Settings settings_;
    bool isActive_ = false;
    bool protectRegion_ = true;

    std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback_ = nullptr;
    bool mousePressed_ = false;
    bool enableDeviationTexture_ = false;

    struct HiddenNeighborTeeth
    {
        struct ToothAndCrown
        {
            std::shared_ptr<DataModel::Tooth> tooth;
            std::shared_ptr<DataModel::Crown> crown;
        };
        ToothAndCrown left;
        ToothAndCrown right;
    } hiddenNeighborTeeth_;
    std::shared_ptr<DataModel::Crown> currentHiddenCrown_;
    bool lockCurrentTooth_ = false;
    boost::signals2::connection showAllTeethConnection_;
    boost::signals2::scoped_connection dataConnection_;
};
