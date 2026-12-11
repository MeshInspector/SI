#include "PredefinedViewWidget.h"

#include "PluginsManager.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

#include "MRMesh/MRViewportId.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

PredefinedViewWidget::OpenCloseButton* sInstance{ nullptr };

} // namespace

PredefinedViewWidget::PredefinedViewWidget( const ButtonsWidgetParams& params, const IButtonsWidget* parent )
  : ChildSegmentedButtonsWidget( "Predefined View", params, parent )
{}

void PredefinedViewWidget::init( MR::Viewer* viewer_ )
{
    const auto& schema = MR::RibbonSchemaHolder::schema();
    auto addButtonIfExists = [&schema, this]( const MR::Vector2i& pos, const std::string& itemName )
    {
        auto it = schema.items.find( itemName );
        if ( it != schema.items.end() )
        {
            addButton( { pos, it->second } );
        }
        else
        {
            Logs::error( "PredefinedViewWidget: Item '{}' not found in ribbon schema", itemName );
        }
    };

    addButtonIfExists( { 1, 0 }, "Fit To Screen" );
    addButtonIfExists(
        { 2, 0 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Back ) );
    addButtonIfExists(
        { 3, 0 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::ChinUp ) );
    addButtonIfExists(
        { 2, 1 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Top ) );
    addButtonIfExists(
        { 1, 2 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Right ) );
    addButtonIfExists(
        { 2, 2 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Front ) );
    addButtonIfExists(
        { 3, 2 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Left ) );
    addButtonIfExists(
        { 2, 3 }, PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Bottom ) );

    ChildSegmentedButtonsWidget::init( viewer_ );
}

void PredefinedViewWidget::draw()
{
    if ( const auto openCloseButton = OpenCloseButton::instance(); openCloseButton->isActive() )
    {
        ChildSegmentedButtonsWidget::draw();
    }
}

PredefinedViewWidget::OpenCloseButton::OpenCloseButton() : PluginParent( "View" )
{
    sInstance = this;
}

PredefinedViewWidget::OpenCloseButton::~OpenCloseButton()
{
    shutdown();

    sInstance = nullptr;
}

PredefinedViewWidget::OpenCloseButton* PredefinedViewWidget::OpenCloseButton::instance()
{
    return sInstance;
}

PredefinedViewPresetMenuItem::PredefinedViewPresetMenuItem( Type type )
  : MR::RibbonMenuItem( sGetViewTypeName( type ) ), type_{ type }
{}

std::string PredefinedViewPresetMenuItem::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    return PluginsManager::isPluginDisabled( "PredefinedViewPresetMenuItem" );
}

bool PredefinedViewPresetMenuItem::action()
{
    switch ( type_ )
    {
    case Type::Back:
        CameraUtils::setBackView( MR::Viewer::instance()->viewport().id );
        break;
    case Type::ChinUp:
        CameraUtils::setChinUpView( MR::Viewer::instance()->viewport().id );
        break;
    case Type::Top:
        CameraUtils::setTopView( MR::Viewer::instance()->viewport().id );
        break;
    case Type::Right:
        CameraUtils::setRightView( MR::Viewer::instance()->viewport().id );
        break;
    case Type::Front:
        CameraUtils::setFrontView( MR::Viewer::instance()->viewport().id );
        break;
    case Type::Left:
        CameraUtils::setLeftView( MR::Viewer::instance()->viewport().id );
        break;
    case Type::Bottom:
        CameraUtils::setBottomView( MR::Viewer::instance()->viewport().id );
        break;
    default:
        return false;
    };
    return true;
}

template <PredefinedViewPresetMenuItem::Type T>
class PredefinedViewPresetMenuItemTemplate : public PredefinedViewPresetMenuItem
{
public:
    PredefinedViewPresetMenuItemTemplate() : PredefinedViewPresetMenuItem( T ) {}
};

using PredefinedViewPresetMenuItemBack = PredefinedViewPresetMenuItemTemplate<PredefinedViewPresetMenuItem::Type::Back>;
using PredefinedViewPresetMenuItemChinUp =
    PredefinedViewPresetMenuItemTemplate<PredefinedViewPresetMenuItem::Type::ChinUp>;
using PredefinedViewPresetMenuItemTop = PredefinedViewPresetMenuItemTemplate<PredefinedViewPresetMenuItem::Type::Top>;
using PredefinedViewPresetMenuItemRight =
    PredefinedViewPresetMenuItemTemplate<PredefinedViewPresetMenuItem::Type::Right>;
using PredefinedViewPresetMenuItemFront =
    PredefinedViewPresetMenuItemTemplate<PredefinedViewPresetMenuItem::Type::Front>;
using PredefinedViewPresetMenuItemLeft = PredefinedViewPresetMenuItemTemplate<PredefinedViewPresetMenuItem::Type::Left>;
using PredefinedViewPresetMenuItemBottom =
    PredefinedViewPresetMenuItemTemplate<PredefinedViewPresetMenuItem::Type::Bottom>;

MR_REGISTER_RIBBON_ITEM( PredefinedViewPresetMenuItemBack )
MR_REGISTER_RIBBON_ITEM( PredefinedViewPresetMenuItemChinUp )
MR_REGISTER_RIBBON_ITEM( PredefinedViewPresetMenuItemTop )
MR_REGISTER_RIBBON_ITEM( PredefinedViewPresetMenuItemRight )
MR_REGISTER_RIBBON_ITEM( PredefinedViewPresetMenuItemFront )
MR_REGISTER_RIBBON_ITEM( PredefinedViewPresetMenuItemLeft )
MR_REGISTER_RIBBON_ITEM( PredefinedViewPresetMenuItemBottom )

using OpenClosePredefinedView = PredefinedViewWidget::OpenCloseButton;

MR_REGISTER_RIBBON_ITEM( OpenClosePredefinedView )
