#pragma once

class IAccumulatingBrush : public MR::MultiListener<MR::MouseMoveListener, MR::MouseDownListener, MR::MouseUpListener>
{
public:
    IAccumulatingBrush( const std::string name ) : toolName_( name ) {}

    bool isActive() const { return isActive_; }
    std::string toolName() const { return toolName_; }

    virtual void setActive( const bool active );
    virtual void drawToolParameters() = 0;
protected:
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;

    virtual bool operationOnMouseUp_() = 0;

    void restoreObjectColoring_();
    struct ColoringBackup
    {
        MR::ColoringType colType;
        std::shared_ptr<MR::FaceColors> faceColorsOrg;
    };
    std::shared_ptr<ColoringBackup> backup_;

    std::shared_ptr<MR::Mesh> mesh;
    const MR::Color selectedColor_ = MR::Color::red();
    bool mousePressed_ = false;
    std::shared_ptr<MR::Object> activeObject_;
    MR::FaceBitSet selectedFaces_;
    const std::string toolName_;
    bool isActive_ = false;
    int influence_ = 7; // measured in triangles which may be not cool
};

class DeleteBrush : public IAccumulatingBrush
{
public:
    DeleteBrush() : IAccumulatingBrush( "Delete" ) {}
    virtual void drawToolParameters() override;
private:
    virtual bool operationOnMouseUp_() override;
};
