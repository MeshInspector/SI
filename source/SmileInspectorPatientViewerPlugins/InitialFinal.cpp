#include "InitialFinal.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/ColorGingiva.h"

#include "DataModelUtils/Gingiva.h"
#include "DataModelUtils/MainThread.h"

#include "DataModel/Gingiva.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

// PS: copy from MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.cpp
class SetViewportConfigPresetMenuItem
{
public:
    enum class Type
    {
        Single,
        Horizontal,
        Vertical,
        Quad,
        Hex,
        Count
    };
    SetViewportConfigPresetMenuItem( Type type );
    virtual void setCustomUpdateViewports(
        const std::function<void( const MR::ViewportMask, MR::ViewportId )>& callback )
    {
        updateViewports_ = callback;
    }
    bool action();
private:
    Type type_;
    std::function<void( const MR::ViewportMask appendedViewports, MR::ViewportId oldActiveViewport )> updateViewports_;
};

SetViewportConfigPresetMenuItem::SetViewportConfigPresetMenuItem( Type type ) : type_{ type }
{
    updateViewports_ = []( const MR::ViewportMask appendedViewports, MR::ViewportId oldActiveViewport )
    {
        auto allObjs =
            MR::getAllObjectsInTree<MR::VisualObject>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Any );

        for ( MR::ViewportId newVpId : appendedViewports )
        {
            for ( auto& obj : allObjs )
            {
                auto masks = obj->getAllVisualizeProperties();
                for ( auto& mask : masks )
                    mask.set( newVpId, mask.contains( oldActiveViewport ) );

                obj->setAllVisualizeProperties( masks );
            }
        }
        for ( const auto& viewport : MR::Viewer::instance()->viewport_list )
            MR::getViewerInstance().viewport( viewport.id ).showAxes( false );
    };
}

bool SetViewportConfigPresetMenuItem::action()
{
    auto& viewer = MR::getViewerInstance();
    auto bounds = viewer.getViewportsBounds();

    float width = MR::width( bounds );
    float height = MR::height( bounds );

    MR::ViewportMask newViewportMask;
    for ( const auto& viewport : viewer.viewport_list )
        newViewportMask |= viewport.id;
    newViewportMask = ~newViewportMask;
    const MR::ViewportId oldViewportId = viewer.viewport().id;
    for ( int i = int( viewer.viewport_list.size() ) - 1; i > 0; --i )
        viewer.erase_viewport( i );

    MR::ViewportRectangle rect;

    switch ( type_ )
    {
    case Type::Vertical:
        rect.min = bounds.min;
        rect.max.x = std::ceil( bounds.min.x + width * 0.5f );
        rect.max.y = bounds.max.y;
        viewer.viewport().setViewportRect( rect );

        rect.min.x = rect.max.x;
        rect.min.y = bounds.min.y;
        rect.max = bounds.max;
        newViewportMask &= MR::ViewportMask( viewer.append_viewport( rect ) );
        updateViewports_( newViewportMask, oldViewportId );

        break;
    case Type::Horizontal:
        rect.min = bounds.min;
        rect.max.x = bounds.max.x;
        rect.max.y = std::ceil( rect.min.y + height * 0.5f );
        viewer.viewport().setViewportRect( rect );

        rect.min.x = bounds.min.x;
        rect.min.y = rect.max.y;
        rect.max = bounds.max;
        newViewportMask &= MR::ViewportMask( viewer.append_viewport( rect ) );
        updateViewports_( newViewportMask, oldViewportId );

        break;
    case Type::Quad:
        {
            rect.min = bounds.min;
            rect.max.x = std::ceil( bounds.min.x + width * 0.5f );
            rect.max.y = std::ceil( bounds.min.y + height * 0.5f );
            viewer.viewport().setViewportRect( rect );

            rect.min.y = rect.max.y;
            rect.max.x = rect.max.x;
            rect.max.y = bounds.max.y;
            MR::ViewportMask appendedViewports = viewer.append_viewport( rect );

            rect.min.x = rect.max.x;
            rect.min.y = bounds.min.y;
            rect.max.x = bounds.max.x;
            rect.max.y = std::ceil( bounds.min.y + height * 0.5f );
            appendedViewports |= viewer.append_viewport( rect );

            rect.min.y = rect.max.y;
            rect.max = bounds.max;
            appendedViewports |= viewer.append_viewport( rect );
            newViewportMask &= appendedViewports;
            updateViewports_( newViewportMask, oldViewportId );
            break;
        }
    case Type::Hex:
        {
            rect.min = bounds.min;
            rect.max.x = std::ceil( bounds.min.x + width * 0.333f );
            rect.max.y = std::ceil( bounds.min.y + height * 0.5f );
            viewer.viewport().setViewportRect( rect );

            rect.min.y = rect.max.y;
            rect.max.x = rect.max.x;
            rect.max.y = bounds.max.y;
            MR::ViewportMask appendedViewports = viewer.append_viewport( rect );

            rect.min.x = rect.max.x;
            rect.min.y = bounds.min.y;
            rect.max.x = std::ceil( bounds.min.x + width * 0.666f );
            rect.max.y = std::ceil( bounds.min.y + height * 0.5f );
            appendedViewports |= viewer.append_viewport( rect );

            rect.min.y = rect.max.y;
            rect.max.y = bounds.max.y;
            appendedViewports |= viewer.append_viewport( rect );

            rect.min.x = rect.max.x;
            rect.min.y = bounds.min.y;
            rect.max.x = bounds.max.x;
            rect.max.y = std::ceil( bounds.min.y + height * 0.5f );
            appendedViewports |= viewer.append_viewport( rect );

            rect.min.y = rect.max.y;
            rect.max = bounds.max;
            appendedViewports |= viewer.append_viewport( rect );
            newViewportMask &= appendedViewports;
            updateViewports_( newViewportMask, oldViewportId );
            break;
        }
    case Type::Single:
    default:
        rect.min.x = bounds.min.x;
        rect.min.y = bounds.min.y;
        rect.max.x = rect.min.x + width;
        rect.max.y = rect.min.y + height;
        viewer.viewport().setViewportRect( rect );
        updateViewports_( {}, {} );
        break;
    }
    return false;
}

template <SetViewportConfigPresetMenuItem::Type T>
class SetViewportConfigPresetMenuItemTemplate : public SetViewportConfigPresetMenuItem
{
public:
    SetViewportConfigPresetMenuItemTemplate() : SetViewportConfigPresetMenuItem( T ) {}
};

using SetSingleViewport = SetViewportConfigPresetMenuItemTemplate<SetViewportConfigPresetMenuItem::Type::Single>;
using SetHorizontalViewport =
    SetViewportConfigPresetMenuItemTemplate<SetViewportConfigPresetMenuItem::Type::Horizontal>;
using SetVerticalViewport = SetViewportConfigPresetMenuItemTemplate<SetViewportConfigPresetMenuItem::Type::Vertical>;
using SetQuadViewport = SetViewportConfigPresetMenuItemTemplate<SetViewportConfigPresetMenuItem::Type::Quad>;
using SetHexViewport = SetViewportConfigPresetMenuItemTemplate<SetViewportConfigPresetMenuItem::Type::Hex>;

SetSingleViewport singleViewport;
SetHorizontalViewport horizontalViewport;
SetVerticalViewport verticalViewport;

void sSetXf( const std::optional<MR::ViewportId> initial, const MR::ViewportId final )
{
    if ( !DataModel::isCaseOpened() )
        return;

    const auto& jawPair = DataModel::getActiveJawPair();
    const bool useVirtualBite = DataModel::isVirtualBiteApplied( jawPair );

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
        {
            if ( initial )
                jaw->setXf(
                    DataModel::getJawTransform(
                        jawPair, jawType, DataModel::StageController::instance().getInitial().index, useVirtualBite ),
                    *initial );
            jaw->setXf(
                DataModel::getJawTransform(
                    jawPair, jawType, DataModel::StageController::instance().getFinal().index, useVirtualBite ),
                final );
        }
    }
    if ( initial )
    {
        for ( auto tooth : DataModel::getTeeth( jawPair ) )
        {
            ( *tooth )->setXf( ( *tooth )->getStages().getInitialXf(), *initial );
        }
    }
}

} // namespace

InitialFinal& InitialFinal::instance()
{
    static InitialFinal instance;
    return instance;
}

bool InitialFinal::enable()
{
    if ( enabled_ )
        return false;

    if ( !DataModel::isCaseOpened() )
        return false;

    enabled_ = true;
    calculateInitGingiva_();

    const auto viewportsBounds = MR::getViewerInstance().getViewportsBounds();
    if ( MR::width( viewportsBounds ) > MR::height( viewportsBounds ) )
    {
        switchType( ViewportsType::Vertical );
    }
    else
    {
        switchType( ViewportsType::Horizontal );
    }

    //    auto& viewportList = MR::Viewer::instanceRef().viewport_list;
    //    CameraUtils::setFrontView( viewportList[0].id );
    return true;
}

bool InitialFinal::disable()
{
    if ( !enabled_ )
        return false;

    enabled_ = false;
    switchType( ViewportsType::Single );
    return true;
}

void InitialFinal::switchType( const ViewportsType type )
{
    if ( viewportsType_ == type )
        return;

    const auto bounds = MR::getViewerInstance().getViewportsBounds();
    if ( viewportsType_ == ViewportsType::Single ) // create second viewport
    {
        if ( MR::width( bounds ) > MR::height( bounds ) )
        {
            verticalViewport.action();

            // swap rects
            const auto rectInit = MR::Viewer::instanceRef().viewport_list[0].getViewportRect();
            const auto rectFinal = MR::Viewer::instanceRef().viewport_list[1].getViewportRect();
            MR::Viewer::instanceRef().viewport_list[1].setViewportRect( rectInit );
            MR::Viewer::instanceRef().viewport_list[0].setViewportRect( rectFinal );
            sSetXf( MR::Viewer::instanceRef().viewport_list[1].id, MR::Viewer::instanceRef().viewport_list[0].id );
            viewportsType_ = ViewportsType::Vertical;
        }
        else
        {
            horizontalViewport.action();
            sSetXf( MR::Viewer::instanceRef().viewport_list[1].id, MR::Viewer::instanceRef().viewport_list[0].id );
            viewportsType_ = ViewportsType::Horizontal;
        }
    }
    else if ( type == ViewportsType::Single )
    {
        singleViewport.action();
        sSetXf( {}, MR::Viewer::instanceRef().viewport_list[0].id );
        viewportsType_ = ViewportsType::Single;
    }
    else
    {
        if ( MR::width( bounds ) > MR::height( bounds ) && viewportsType_ == ViewportsType::Horizontal )
        {
            float width = MR::width( bounds );

            MR::ViewportRectangle rect;
            rect.min = bounds.min;
            rect.max.x = std::ceil( bounds.min.x + width * 0.5f );
            rect.max.y = bounds.max.y;
            MR::Viewer::instanceRef().viewport_list[1].setViewportRect( rect );

            rect.min.x = rect.max.x;
            rect.min.y = bounds.min.y;
            rect.max = bounds.max;
            MR::Viewer::instanceRef().viewport_list[0].setViewportRect( rect );

            viewportsType_ = ViewportsType::Vertical;
        }
        else if ( MR::width( bounds ) < MR::height( bounds ) && viewportsType_ == ViewportsType::Vertical )
        {
            float height = MR::height( bounds );

            MR::ViewportRectangle rect;
            rect.min = bounds.min;
            rect.max.x = bounds.max.x;
            rect.max.y = std::ceil( rect.min.y + height * 0.5f );
            MR::Viewer::instanceRef().viewport_list[0].setViewportRect( rect );

            rect.min.x = bounds.min.x;
            rect.min.y = rect.max.y;
            rect.max = bounds.max;
            MR::Viewer::instanceRef().viewport_list[1].setViewportRect( rect );

            viewportsType_ = ViewportsType::Horizontal;
        }
    }

    if ( viewportsType_ != ViewportsType::Single )
    {
        const auto initViewport = MR::Viewer::instanceRef().viewport_list[1].id;
        const auto& jawPair = DataModel::getActiveJawPair();

        // the initial view hides what comes later: a tooth or a pontic shows if it is presented on the initial stage
        const int initialStage = DataModel::StageController::instance().getInitial().index;
        for ( const std::shared_ptr<DataModel::Tooth>& tooth :
              DataModel::getTeeth( jawPair, JawType::Unknown, DataModel::ExactToothType::Any ) )
        {
            tooth->setVisible(
                DataModel::isToothPresented( jawPair, tooth->getToothID(), initialStage ), initViewport );
        }

        if ( initGingivaUpper_ )
        {
            initGingivaUpper_->setVisible( true, initViewport );
        }
        if ( initGingivaLower_ )
        {
            initGingivaLower_->setVisible( true, initViewport );
        }
        if ( auto gingiva = DataModel::getGingiva( jawPair, JawType::Upper ) )
            gingiva->setVisible( false, initViewport );
        if ( auto gingiva = DataModel::getGingiva( jawPair, JawType::Lower ) )
            gingiva->setVisible( false, initViewport );
    }

    for ( const auto& viewport : MR::Viewer::instanceRef().viewport_list )
    {
        MR::Viewer::instance()
            ->viewport( viewport.id )
            .preciseFitDataToScreenBorder(
                { CameraUtils::defaultCameraFitScale(), false, MR::FitMode::SelectableObjects } );
    }
}

void InitialFinal::calculateInitGingiva_()
{
    if ( !DataModel::isCaseOpened() )
        return;

    if ( initGingivaUpper_ || initGingivaLower_ )
        return;

    const auto& jawPair = DataModel::getActiveJawPair();
    const int intitStageIdx = DataModel::StageController::instance().getInitial().index;
    const auto teeth = DataModel::getTeethPresented( jawPair, intitStageIdx );
    DentalContainer<MR::AffineXf3f> teethTransforms;
    for ( const auto& tooth : teeth )
    {
        const auto xfInit = DataModel::calcToothStageTransform( *tooth, intitStageIdx );
        teethTransforms[tooth.id()] = xfInit;
    }

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
        {
            if ( auto gingiva = DataModel::getGingiva( jawPair, jawType ) )
            {
                auto gingivaData = generateGingivaData(
                    jawPair, jawType, teeth, teethTransforms, nullptr, Coloring::getColorGumParamsRef(), true );
                if ( !gingivaData )
                {
                    Logs::error( "Initial gingiva of the {} jaw: {}", toString( jawType ), gingivaData.error() );
                    continue;
                }
                // a clone leaves the children behind, so a real gingiva's copy takes no zero stage of its own
                const auto clonedGingiva = std::dynamic_pointer_cast<DataModel::Gingiva>( gingiva->clone() );
                gingivaData->gingiva = clonedGingiva;
                std::vector<GingivaData> gingivaDatas;
                gingivaDatas.push_back( std::move( *gingivaData ) );
                Gingiva::applyOnMainThread( std::move( gingivaDatas ), Threading::MainThread::viewer() );
                jaw->addChild( clonedGingiva );
                clonedGingiva->setVisible( false );

                if ( jawType == JawType::Upper )
                    initGingivaUpper_ = std::move( clonedGingiva );
                else
                    initGingivaLower_ = std::move( clonedGingiva );
            }
        }
    }
}
