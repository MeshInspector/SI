#include "EditableArchWidget.h"

#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "DataModel/Arch.h"

#include "MRMesh/MRSceneRoot.h"

EditableArchWidget::EditableArchWidget(
    MR::Viewer* viewer, const std::shared_ptr<IArchForm>& archForm, const MR::Color& color,
    const int numberOfShapeControls, const std::shared_ptr<DataModel::Jaw>& jaw )
  : arch_( makeAutoDetachObject( std::make_shared<DataModel::Arch>() ) ),
    archFormWidget_( viewer, archForm, color, numberOfShapeControls, jaw )
{
    const float width = MLHelpers::getConfig<float, "technical.Arch.width">();
    ( *arch_ )->setLineWidth( width );
    ( *arch_ )->setFrontColor( color, false );
    ( *arch_ )->setArchForm( archForm->clone() );
    ( *arch_ )->setAncillary( true );
    jaw->addChild( *arch_ );

    archFormWidget_.onStartModifyCallback = [this]( const std::shared_ptr<IArchForm>& startArchForm )
    {
        if ( onStartModifyCallback )
        {
            onStartModifyCallback( startArchForm );
        }
    };
    archFormWidget_.onProgressModifyCallback =
        [this]( const std::shared_ptr<IArchForm>&, const std::shared_ptr<IArchForm>& actualArchForm )
    {
        ( *arch_ )->setArchForm( actualArchForm );
        if ( onProgressModifyCallback )
        {
            onProgressModifyCallback( archFormWidget_.getDefaultArchForm(), actualArchForm );
        }
    };
    archFormWidget_.onFinishModifyCallback =
        [this]( const std::shared_ptr<IArchForm>& startArchForm, const std::shared_ptr<IArchForm>& finalArchForm )
    {
        ( *arch_ )->setArchForm( finalArchForm );
        if ( onFinishModifyCallback )
        {
            onFinishModifyCallback( startArchForm, finalArchForm );
        }
    };
}

EditableArchWidget::~EditableArchWidget()
{}

void EditableArchWidget::updateToArchObjectState()
{
    archFormWidget_.setArchForm( ( *arch_ )->getArchForm() );
}

void EditableArchWidget::updateArchform( const std::shared_ptr<IArchForm>& archForm )
{
    ( *arch_ )->setArchForm( archForm->clone() );
    archFormWidget_.setArchForm( archForm );
}

void EditableArchWidget::resetArchForm( const std::shared_ptr<IArchForm>& archForm )
{
    ( *arch_ )->setArchForm( archForm->clone() );
    archFormWidget_.resetArchForm( archForm );
}
