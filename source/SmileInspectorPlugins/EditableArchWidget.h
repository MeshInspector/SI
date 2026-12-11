#pragma once

#include "ArchFormEditorWidget.h"

namespace DataModel
{
class Arch;
}

class EditableArchWidget
{
public:
    EditableArchWidget(
        MR::Viewer* viewer, const std::shared_ptr<IArchForm>& archForm, const MR::Color& color,
        const int numberOfShapeControls, const std::shared_ptr<DataModel::Jaw>& jaw );
    ~EditableArchWidget();
    void updateArchform( const std::shared_ptr<IArchForm>& archForm );
    // The arch object and the editor take the arch as the one to start from and show
    void resetArchForm( const std::shared_ptr<IArchForm>& archForm );
    const std::shared_ptr<IArchForm>& getDefaultArchForm() const { return archFormWidget_.getDefaultArchForm(); }
    const std::shared_ptr<IArchForm>& getStartArchForm() const { return archFormWidget_.getStartArchForm(); }
    const std::shared_ptr<IArchForm>& getActualArchForm() const { return archFormWidget_.getActualArchForm(); }
    const std::shared_ptr<DataModel::Arch>& getArchObj() const { return *arch_; }
    void updateToArchObjectState();

    std::function<void( const std::shared_ptr<IArchForm>& startArchForm )> onStartModifyCallback;
    std::function<void(
        const std::shared_ptr<IArchForm>& startArchForm, const std::shared_ptr<IArchForm>& actualArchForm )>
        onProgressModifyCallback;
    std::function<void(
        const std::shared_ptr<IArchForm>& startArchForm, const std::shared_ptr<IArchForm>& finalArchForm )>
        onFinishModifyCallback;

    int getNumberOfShapeControls() const { return archFormWidget_.getNumberOfShapeControls(); }
    void setNumberOfShapeControls( const int numberOfShapeControls )
    {
        archFormWidget_.setNumberOfShapeControls( numberOfShapeControls );
    }
    void switchToDefaultArchForm() { archFormWidget_.switchToDefaultArchForm(); }
private:
    const std::shared_ptr<std::shared_ptr<DataModel::Arch>> arch_;
    ArchFormEditorWidget archFormWidget_;
};
