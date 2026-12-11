#include "TeethNumerationLabelsPlugin.h"

#include "Gui2D.h"
#include "SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DataModel/Pontics.h"

#include "MRSymbolMesh/MRObjectLabel.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

TeethNumerationLabelsPlugin* sInstance{ nullptr };

std::string labelFor( const ToothID id )
{
    return id.isValid() ? toString( id ) : "??";
}

} // namespace

TeethNumerationLabelsPlugin::TeethNumerationLabelsPlugin() : SmileBasePlugin( "Teeth Numeration" )
{
    sInstance = this;
}

TeethNumerationLabelsPlugin::~TeethNumerationLabelsPlugin()
{
    sInstance = nullptr;
}

TeethNumerationLabelsPlugin* TeethNumerationLabelsPlugin::instance()
{
    return sInstance;
}

std::string TeethNumerationLabelsPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    const auto checkCrownsExists = DataModel::checkCrownsExists( DataModel::getActiveJawPair() );
    const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() );
    if ( !checkCrownsExists && !checkTeethExists )
        return checkCrownsExists.error();

    return {};
}

bool TeethNumerationLabelsPlugin::onSmilePluginEnable_()
{
    // restore default settings.
    needHideNumerationIfObscured = true;
    labelType = ToothNumberLabelMode::ObjectLabel;

    shownToothIdFormat_ = toothIdFormat();
    updateLabels();

    return true;
}

bool TeethNumerationLabelsPlugin::onSmilePluginDisable_()
{
    removeLabels();
    return true;
}

void TeethNumerationLabelsPlugin::drawDialog( ImGuiContext* )
{
    // the label texts are built once, so a notation switched while the plugin is open has to re-render them
    if ( shownToothIdFormat_ != toothIdFormat() )
    {
        shownToothIdFormat_ = toothIdFormat();
        refreshLabelTexts_();
    }

    if ( needHideNumerationIfObscured )
        hideNumerationIfObscured();

    redrawGui2d();
}

std::optional<ToothID> TeethNumerationLabelsPlugin::redrawGui2d()
{
    std::optional<ToothID> toothIdPressed = std::nullopt;
    for ( const auto& label : labels_ )
    {
        std::optional<ToothID> isLabelPressedWithToothId = label->draw2D( viewer, label.id() );
        if ( isLabelPressedWithToothId )
            toothIdPressed = isLabelPressedWithToothId; // Do not return for finish draw all labels
    }
    return toothIdPressed;
}

void TeethNumerationLabelsPlugin::hideNumerationIfObscured()
{
    const auto xdir = CameraUtils::CameraDirection::getRightView().dir;
    const auto ydir = CameraUtils::CameraDirection::getFrontView().dir;
    const auto zdir = CameraUtils::CameraDirection::getBottomView().dir;

    const auto cameraPoint = viewer->viewport().getCameraPoint();

    const auto cameraX = MR::dot( xdir, cameraPoint );
    const auto cameraY = MR::dot( ydir, cameraPoint );
    const auto cameraZ = MR::dot( zdir, cameraPoint );

    const bool largestX = std::fabs( cameraX ) > std::fabs( cameraY ) && std::fabs( cameraX ) > std::fabs( cameraZ );
    const bool largestY = !largestX && std::fabs( cameraY ) > std::fabs( cameraZ );

    const auto upperJaw = DataModel::getJaw( DataModel::getActiveJawPair(), JawType::Upper );
    const auto lowerJaw = DataModel::getJaw( DataModel::getActiveJawPair(), JawType::Lower );
    const bool upperVisible = upperJaw && upperJaw->isVisible( viewer->viewport().id );
    const bool lowerVisible = lowerJaw && lowerJaw->isVisible( viewer->viewport().id );

    for ( const auto& label : labels_ )
    {
        if ( largestX )
        {
            if ( cameraX < 0.f )
            {
                if ( label.id().isRightSide() )
                {
                    label->setVisible( true );
                }
                else
                {
                    label->setVisible( false );
                }
            }
            else
            {
                if ( label.id().isLeftSide() )
                {
                    label->setVisible( true );
                }
                else
                {
                    label->setVisible( false );
                }
            }
        }
        else if ( largestY )
        {
            if ( cameraY < 0.f )
            {
                if ( label.id().isIncisor() || label.id().isCanine() )
                    label->setVisible( true );
                else
                    label->setVisible( false );
            }
            else
            {
                if ( label.id().isMolar() || label.id().isPremolar() )
                    label->setVisible( true );
                else
                    label->setVisible( false );
            }
        }
        else
        {
            if ( cameraZ < 0.f )
            {
                if ( label.id().isLower() || !lowerVisible )
                    label->setVisible( true );
                else
                    label->setVisible( false );
            }
            else
            {
                if ( label.id().isUpper() || !upperVisible )
                    label->setVisible( true );
                else
                    label->setVisible( false );
            }
        }
    }
}

void TeethNumerationLabelsPlugin::removeLabels()
{
    if ( !labels_.empty() )
    {
        for ( const auto& label : labels_ )
        {
            label->remove();
        }
        labels_.clear();
    }
}

void TeethNumerationLabelsPlugin::refreshLabelTexts_()
{
    for ( const ToothID id : labels_.index() )
        labels_[id].setText( labelFor( id ) );
}

void TeethNumerationLabelsPlugin::updateLabels()
{
    bool teethLabels = false;
    bool crownLabels = false;
    for ( const auto& jaw : DataModel::getActiveJaws() )
    {
        if ( jaw )
        {
            if ( const auto crowns = DataModel::getCrownsTree( DataModel::getActiveJawPair(), jaw->getJawType() ) )
                crownLabels = crownLabels || crowns->isVisible();
            if ( const auto teeth = DataModel::getTeethTree( DataModel::getActiveJawPair(), jaw->getJawType() ) )
                teethLabels = teethLabels || teeth->isVisible();
            // Pontics are labelled together with teeth (createTeethLabels_ collects both).
            if ( const auto pontics = DataModel::getPonticsTree( DataModel::getActiveJawPair(), jaw->getJawType() ) )
                teethLabels = teethLabels || pontics->isVisible();
        }
    }

    if ( teethLabels )
        createTeethLabels_();
    else if ( crownLabels )
        createCrownLabels_();
}

void TeethNumerationLabelsPlugin::createLabels(
    const DentalContainer<MR::FaceBitSet>& faces, const std::shared_ptr<DataModel::JawScan>& scan )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    const auto xf = labelType == ToothNumberLabelMode::ButtonGui2D ? scan->worldXf() : MR::AffineXf3f{};
    for ( const auto& toothFaces : faces )
    {
        Logs::trace(
            "createLabels : {} - {} : {} ", toothFaces.id().fdi(), (int)( toothFaces.id().jawType() ),
            (int)( scan->getJawType() ) );
        if ( ( toothFaces.id().jawType() == scan->getJawType() ) || ( !toothFaces.id().isValid() ) )
        {
            const auto& toothArea = *toothFaces;
            auto center = scan->meshPtr()->computeBoundingBox( &toothArea ).center();
            createLabel_( scan, toothFaces.id(), xf( center ) );
        }
    }
}

void TeethNumerationLabelsPlugin::createTeethLabels_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( jawPair, JawType::Unknown, DataModel::ExactToothType::Any ) )
    {
        const auto xf = ( labelType == ToothNumberLabelMode::ButtonGui2D ) ? tooth->worldXf() : MR::AffineXf3f{};
        createLabel_( tooth, tooth->getToothID(), xf( tooth->getOrigin() ) );
    }
}

void TeethNumerationLabelsPlugin::createCrownLabels_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair ) )
    {
        const auto xf = ( labelType == ToothNumberLabelMode::ButtonGui2D ) ? crown->worldXf() : MR::AffineXf3f{};
        createLabel_( crown, crown->getToothID(), xf( crown->getBoundingBox().center() ) );
    }
}

void TeethNumerationLabelsPlugin::createLabel_(
    const std::shared_ptr<MR::VisualObject>& obj, const ToothID id, const MR::Vector3f& pos )
{
    Logs::trace( "createLabel_ for : {} for {}", id.fdi(), obj->name() );

    MR::Color color{ MLHelpers::getConfig<MR::Vector3f, "technical.TeethLabels.color">() };
    MR::Color backColor{ MLHelpers::getConfig<MR::Vector3f, "technical.TeethLabels.backgroundColor">() };

    if ( !obj->globalVisibility() )
        return;

    if ( ( !labels_[id].isValid() ) && ( labelType == ToothNumberLabelMode::ObjectLabel ) )
    {
        auto label = std::make_shared<MR::ObjectLabel>();
        // a label is meshed from a single font with no fallback, and this one carries both the ASCII a pontic
        // label needs and the Palmer glyphs
        label->setFontPath( Utils::Platform::findFontFile( u8"SmileInspectorPalmer.ttf" ) );
        label->setAncillary( true );
        label->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        label->setVisualizeProperty( true, MR::LabelVisualizePropertyType::Background, MR::ViewportMask::all() );
        label->setFrontColor( color, false );
        label->setBackColor( backColor );
        // Font height is in framebuffer pixels — multiplying by UI::scale()
        // (≈ devicePixelRatio on web, 1 on desktop non-hidpi) gives the same
        // physical size in CSS pixels on any device. Without the scale the
        // labels are ~8 CSS px on a DPR=3 phone and effectively unreadable.
        label->setFontHeight( MLHelpers::getConfig<float, "technical.TeethLabels.fontHeight">() * MR::UI::scale() );

        labels_[id] = ToothNumberLabel( label );
    }
    else if ( ( !labels_[id].isValid() ) && ( labelType == ToothNumberLabelMode::ButtonGui2D ) )
    {
        labels_[id] = ToothNumberLabel();
    }

    if ( labelType == ToothNumberLabelMode::ObjectLabel )
    {
        obj->addChild( labels_[id].getObjectLabel() );
    }
    labels_[id].setVisible( true );
    labels_[id].setLabel( { labelFor( id ), pos } );
}

void ToothNumberLabel::remove() const
{
    if ( ( objectLabel_ ) && ( mode_ == ToothNumberLabelMode::ObjectLabel ) )
        objectLabel_->detachFromParent();
}

void ToothNumberLabel::setVisible( bool isVisible ) const
{
    if ( ( objectLabel_ ) && ( mode_ == ToothNumberLabelMode::ObjectLabel ) )
        objectLabel_->setVisible( isVisible );
    isVisible_ = isVisible;
}

void ToothNumberLabel::setText( const std::string& text )
{
    if ( !label_ )
        return;
    setLabel( { text, label_->position } );
}

void ToothNumberLabel::setLabel( const MR::PositionedText& label )
{
    if ( ( objectLabel_ ) && ( mode_ == ToothNumberLabelMode::ObjectLabel ) )
        objectLabel_->setLabel( label );
    label_ = label;
}

bool ToothNumberLabel::isValid() const
{
    if ( mode_ == ToothNumberLabelMode::ObjectLabel )
        return objectLabel_ != nullptr;
    else
        return label_ != std::nullopt;
}

ToothNumberLabel::ToothNumberLabel( const std::shared_ptr<MR::ObjectLabel>& objectLabel )
{
    objectLabel_ = objectLabel;
    mode_ = ToothNumberLabelMode::ObjectLabel;
};

std::optional<ToothID> ToothNumberLabel::draw2D( MR::Viewer* viewer, const ToothID& tid ) const
{
    // objectLabels no need to redraw every frame
    if ( mode_ != ToothNumberLabelMode::ButtonGui2D )
        return std::nullopt;

    if ( isValid() && ( isVisible_ ) )
    {
        auto position2D = transformToScreenCoords( viewer->viewport(), label_->position );
        if ( HelpersUI::Gui2D::drawTextButton( position2D, label_->text ) )
        {
            return tid;
        }
    }
    return std::nullopt;
}

MR_REGISTER_RIBBON_ITEM( TeethNumerationLabelsPlugin )
