#include "SceneListWidget.h"

#include "MRViewer/MRRibbonMenu.h"

namespace
{
SceneListWidget* sInstance{ nullptr };
}

SceneListWidget::SceneListWidget() : SmileBasePlugin( "Scene List" )
{
    sInstance = this;
}

SceneListWidget::~SceneListWidget()
{
    sInstance = nullptr;
}

SceneListWidget* SceneListWidget::instance()
{
    return sInstance;
}

void SceneListWidget::initialize()
{
    if ( const auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
    {
        ribbonMenu->setSceneSize( { 0, 0 } );
    }
}

bool SceneListWidget::onSmilePluginEnable_()
{
    if ( const auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
    {
        // nothing saved yet: the default width both applications start with, so the viewports make room for it
        ribbonMenu->setSceneSize( savedSceneSize_.x > 0 ? savedSceneSize_ : MR::Vector2i{ 310, 0 } );
        return true;
    }
    return false;
}

bool SceneListWidget::onSmilePluginDisable_()
{
    if ( const auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
    {
        savedSceneSize_ = ribbonMenu->getSceneSize();
        ribbonMenu->setSceneSize( { 0, 0 } );
        return true;
    }
    return false;
}

MR_REGISTER_RIBBON_ITEM( SceneListWidget )
