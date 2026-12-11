#pragma once

class IArchForm;

class ArchFormEditorWidget
  : public MR::MultiListener<
        MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener, MR::KeyDownListener, MR::KeyUpListener>
{
public:
    ArchFormEditorWidget(
        MR::Viewer* viewer, const std::shared_ptr<IArchForm>& archForm, const MR::Color& controlColor,
        const int numberOfShapeControls, const std::shared_ptr<DataModel::Jaw>& jaw );
    virtual ~ArchFormEditorWidget();

    bool isArchFormChanged() const;
    void switchToDefaultArchForm();
    void setArchForm( const std::shared_ptr<IArchForm>& archForm );
    // Makes the arch the one the editor starts from as well as the one it shows, as if it had been opened on it
    void resetArchForm( const std::shared_ptr<IArchForm>& archForm );

    std::function<void( const std::shared_ptr<IArchForm>& startArchForm )> onStartModifyCallback;
    std::function<void(
        const std::shared_ptr<IArchForm>& startArchForm, const std::shared_ptr<IArchForm>& actualArchForm )>
        onProgressModifyCallback;
    std::function<void(
        const std::shared_ptr<IArchForm>& startArchForm, const std::shared_ptr<IArchForm>& finalArchForm )>
        onFinishModifyCallback;

    const std::shared_ptr<IArchForm>& getDefaultArchForm() const { return defaultArchForm_; }
    const std::shared_ptr<IArchForm>& getStartArchForm() const { return startArchForm_; }
    const std::shared_ptr<IArchForm>& getActualArchForm() const { return actualArchForm_; }

    int getNumberOfShapeControls() const { return numberOfShapeControls_; }
    void setNumberOfShapeControls( const int numberOfShapeControls );
protected:
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onKeyDown_( int key, int modifier ) override;
    virtual bool onKeyUp_( int key, int modifier ) override;
private:
    void createControls_();
    void updateControls_( const std::vector<float>& controlPoints );
    void switchToArchForm_( const std::shared_ptr<IArchForm>& archForm );

    MR::Viewer* viewer_;
    const std::shared_ptr<DataModel::Jaw> jaw_;
    std::shared_ptr<IArchForm> defaultArchForm_;
    std::shared_ptr<IArchForm> startArchForm_;
    std::shared_ptr<IArchForm> actualArchForm_;

    const MR::Color controlColor_;
    int numberOfShapeControls_ = 0;

    std::vector<std::shared_ptr<std::shared_ptr<MR::ObjectMesh>>> controls_;
    std::shared_ptr<MR::VisualObject> pickedControl_;
    MR::PointOnObject pointOnControl_;
    MR::Vector3f startMovePosition_;

    void setControlsDepthTest( bool );
};
