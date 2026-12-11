#pragma once

#include "SmileBasePlugin.h"

#include "MRMesh/MRPositionedText.h"

/*
 * Plugin shows numeration labels on teeth
 */
namespace MR
{
class ObjectLabel;
}

enum class ToothNumberLabelMode
{
    ObjectLabel,
    ButtonGui2D
};

class ToothNumberLabel
{
    ToothNumberLabelMode mode_ = ToothNumberLabelMode::ButtonGui2D;
    std::optional<MR::PositionedText> label_;
    std::shared_ptr<MR::ObjectLabel> objectLabel_;
    mutable bool isVisible_ = false;
public:
    COREPLUGINS_API ToothNumberLabel( const std::shared_ptr<MR::ObjectLabel>& objectLabel );
    COREPLUGINS_API ToothNumberLabel() = default; // default constructor creates ButtonGui2D label;

    // Remove current label, different action depends from type.
    COREPLUGINS_API void remove() const;

    // Setup visibility for  current label, different action depends from type.
    COREPLUGINS_API void setVisible( bool isVisible ) const;

    // Setup label text or position.
    COREPLUGINS_API void setLabel( const MR::PositionedText& label );

    // Setup label text only, keeping the position it was placed at.
    COREPLUGINS_API void setText( const std::string& text );

    // Check is given label still valid (i.e. object [for ObjectLabel type] exist and label text or position setup
    COREPLUGINS_API bool isValid() const;

    // get source MR::Object for ObjectLabel type
    COREPLUGINS_API std::shared_ptr<MR::ObjectLabel>& getObjectLabel() { return objectLabel_; };

    // for ButtonGui2D type we need to redraw buttons every frame
    COREPLUGINS_API std::optional<ToothID> draw2D( MR::Viewer* viewer, const ToothID& tid ) const;
};

class TeethNumerationLabelsPlugin : public SmileBasePlugin
{
public:
    TeethNumerationLabelsPlugin();
    virtual ~TeethNumerationLabelsPlugin();

    COREPLUGINS_API static TeethNumerationLabelsPlugin* instance();

    COREPLUGINS_API void createLabels(
        const DentalContainer<MR::FaceBitSet>& faces, const std::shared_ptr<DataModel::JawScan>& scan );

    COREPLUGINS_API void removeLabels();

    COREPLUGINS_API virtual bool blocking() const override { return false; };

    COREPLUGINS_API virtual void drawDialog( ImGuiContext* ) override;

    COREPLUGINS_API void updateLabels();

    // For each label redraw Gui2D in case of it need
    COREPLUGINS_API std::optional<ToothID> redrawGui2d();
    // If the teeth in front obscured (covered) the tooth number, it will no longer be displayed.
    COREPLUGINS_API void hideNumerationIfObscured();

    // All this public settings, must setup to default  every time when we enable plugin.
    bool needHideNumerationIfObscured = true;
    ToothNumberLabelMode labelType = ToothNumberLabelMode::ObjectLabel;
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void createTeethLabels_();
    void createCrownLabels_();
    void createLabel_( const std::shared_ptr<MR::VisualObject>& obj, const ToothID id, const MR::Vector3f& pos );

    // Re-renders the numbers of the labels that already exist, wherever they are and whether they are shown.
    void refreshLabelTexts_();

    DentalContainer<ToothNumberLabel> labels_;
    ToothIdFormat shownToothIdFormat_ = ToothIdFormat::FDI;
};
