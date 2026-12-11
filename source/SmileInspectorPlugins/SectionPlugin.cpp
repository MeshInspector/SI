#include "SectionPlugin.h"

#include "DataModelUtils/i18n.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRObjectPoints.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPlaneObject.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolylineTrimWithPlane.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRTimer.h"
#include "MRPch/MRSpdlog.h"
#include "MRViewer/ImGuiHelpers.h"
#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontHolder.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRSceneCache.h"
#include "MRViewer/MRShortcutManager.h"
#include "MRViewer/MRUIStyle.h"
#include "MRViewer/MRViewport.h"
#include "MRVoxels/MRObjectVoxels.h"

#include <imgui_internal.h>

#include <variant>

namespace ObjectSection
{

using namespace MR;

namespace
{
constexpr float padding = 10.0f;
constexpr float menuHeight = 190.f;

bool iconButton( const char* label, const Vector2f& size = Vector2f( 0, 0 ), ImGuiKey key = ImGuiKey_None )
{
    RibbonFontHolder iconsFont( MR::RibbonFontManager::FontType::Icons, MR::cDefaultFontSize / MR::cBigIconSize );
    bool res = UI::button( label, size, key );
    iconsFont.popFont();
    return res;
}

}

SectionPlugin::SectionPlugin():
    PluginParent( cItemName, StatePluginTabs::Analysis )
{
    numTakenColors_.fill( 0 );
    recolorFunction = [this] ( std::shared_ptr<VisualObject> obj, int id )->Color
    {
        if ( id == -1 || !obj )
        {
            Vector4f col = ImGui::GetStyleColorVec4( ImGuiCol_Text );
            return Color( col );
        }

        auto [it, inserted] = newColors_.insert( { obj, {} } );
        if ( !inserted )
            return it->second.color;

        int minTakenId = numTakenColors_[0];
        id = 0;
        for ( int i = 1; i < numTakenColors_.size(); ++i )
        {
            if ( numTakenColors_[i] >= minTakenId )
                continue;
            minTakenId = numTakenColors_[i];
            id = i;
        }

        ++numTakenColors_[id];

        Vector3f recolored;
        ImGui::ColorConvertHSVtoRGB( float( 6 * id % 32 ) / 32.0f, 1.0f, 1.0f, recolored.x, recolored.y, recolored.z );
        auto col = Color( recolored );

        it->second = TakenColor{ .color = col,.id = uint8_t( id ) };
        return col;
    };
}

SectionPlugin *SectionPlugin::instance()
{
    static auto* self = [] () -> SectionPlugin*
    {
        if ( const auto * item = RibbonSchemaHolder::findItem( cItemName ) )
            return dynamic_cast<SectionPlugin*>( item->item.get() );
        return nullptr;
    }( );
    return self;
}

void SectionPlugin::drawDialog( ImGuiContext* )
{
    auto menuWidth = 400.0f * UI::scale();
    if ( !ImGuiBeginWindow_( { .width = menuWidth } ) )
        return;

    ImGui::Plane( planeWidget_ );

    if ( !planeWidget_.getPlaneObject() )
        UI::transparentText("%s", _tr("Clip object to get cross section") );
    else
        drawMainDialog_();

    ImGui::EndCustomStatePlugin();

    if ( showSectionWindow_ && planeWidget_.getPlaneObject() )
        drawSectionWindow_();
}

std::string SectionPlugin::isAvailable( const std::vector<std::shared_ptr<const Object>>& ) const
{
    if ( SceneCache::getAllObjects<VisualObject, ObjectSelectivityType::Selectable>().empty() )
        return _tr("At least one object should be in the scene");
    return "";
}

void SectionPlugin::undefinePlane()
{
    planeWidget_.updatePlane( Plane3f() );
    planeWidget_.undefinePlane();
}

void SectionPlugin::showSelectedOnlyInSectionWindow( bool showSelectedOnly )
{
    showSelectedOnlyInSectionWindow_ = showSelectedOnly;
}

void SectionPlugin::enableRecoloringInScene( bool on )
{
    if ( on == recoloringAffectScene_ )
        return;
    recoloringAffectScene_ = on;
    recolorObjectsInScene_( isRecolored_ );
}

void SectionPlugin::setPlane( const MR::Plane3f& plane )
{
    planeWidget_.definePlane();
    planeWidget_.updatePlane( plane );
}

void SectionPlugin::drawMainDialog_()
{
    ImGui::PushStyleVar( ImGuiStyleVar_ItemInnerSpacing, { cDefaultItemSpacing * UI::scale(), cDefaultItemSpacing * UI::scale() } );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 2 * cDefaultItemSpacing * UI::scale(), cDefaultWindowPaddingY * UI::scale() } );

    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { cCheckboxPadding * UI::scale(), cCheckboxPadding * UI::scale() } );
    ImGui::SameLine();
    if ( UI::checkbox( _tr("Clip Objects"), &clipObjects_ ) )
        visuallyClipAllObjectsByPlane_( clipObjects_ );

    ImGui::SameLine();
    bool recolorScene = isRecolored_ && recoloringAffectScene_;
    if ( UI::checkbox( _tr("Recolor Objects"), &recolorScene ) )
    {
        if ( recolorScene )
            isRecolored_ = recoloringAffectScene_ = true;
        else
            recoloringAffectScene_ = false;
        recolorObjectsInScene_( isRecolored_ );
    }
    ImGui::PopStyleVar( 2 );

    if ( RibbonButtonDrawer::CustomCollapsingHeader( _tr("Animation") ) )
    {
        ImVec2 btnSize = ImVec2( 26 * UI::scale(), 26 * UI::scale() );
        if ( iconButton( "\xef\x81\x88", btnSize ) ) // U+f048 - first
        {
            auto plane = planeWidget_.getPlane();
            const auto drange = getTouchPlanes( allObjectsWorldBox_, plane.n );
            planeWidget_.setLocalShift( planeWidget_.getLocalShift() + drange.min - plane.d );
            plane.d = drange.min;
            planeWidget_.updatePlane( plane, false );
        }
        UI::setTooltipIfHovered( _tr("Shifts section plane to its lowest extreme") );

        ImGui::SameLine( 0, 2 * UI::scale() );
        if ( iconButton( animation_ ?
            "\xef\x81\x8c" :// U+f04c - pause
            "\xef\x81\x8b", // U+f04b - play
            btnSize ) )
        {
            animation_ = !animation_;
        }
        if ( animation_ )
            UI::setTooltipIfHovered( _tr("Stops section plane movement") );
        else
            UI::setTooltipIfHovered( _tr("Starts section plane movement") );

        ImGui::SameLine( 0, 2 * UI::scale() );
        if ( iconButton( "\xef\x81\x91", btnSize ) ) // U+f051 - last
        {
            auto plane = planeWidget_.getPlane();
            const auto drange = getTouchPlanes( allObjectsWorldBox_, plane.n );
            planeWidget_.setLocalShift( planeWidget_.getLocalShift() + drange.max - plane.d );
            plane.d = drange.max;
            planeWidget_.updatePlane( plane, false );
        }
        UI::setTooltipIfHovered( _tr("Shifts section plane to its largest extreme") );

        ImGui::SameLine();
        auto backupPosY = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY( backupPosY + btnSize.y * 0.5f - cCheckboxPadding * UI::scale() - ImGui::GetTextLineHeight() * 0.5f );
        UI::checkbox( _tr("Auto Repeat"), &autoRepeat_ );
        UI::setTooltipIfHovered( _tr("As soon as section plane reaches its largest extreme, restarts the movement from its lowest extreme") );

        ImGui::SameLine();
        ImGui::SetNextItemWidth( 110.0f * UI::scale() );
        ImGui::SetCursorPosY( backupPosY + btnSize.y * 0.5f - ImGui::GetFrameHeight() * 0.5f );
        UI::drag<LengthUnit>( _tr("Speed"), animationSpeed_, 0.001f, -1000.0f, 1000.0f );
        UI::setTooltipIfHovered( _tr("The speed of section movement in length units per second. The sign of this value specifies the direction of movement.") );
    }

    if ( RibbonButtonDrawer::CustomCollapsingHeader( _tr("Section Window"), ImGuiTreeNodeFlags_DefaultOpen ) )
    {
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 2 * cDefaultItemSpacing * UI::scale(), ImGui::GetStyle().ItemSpacing.y } );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { cCheckboxPadding * UI::scale(), cCheckboxPadding * UI::scale() } );

        auto backupPosY = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY( backupPosY + cGradientButtonFramePadding * UI::scale() - cCheckboxPadding * UI::scale() );
        UI::checkbox( _tr("Show"), &showSectionWindow_ );
        UI::setTooltipIfHovered( _tr("Whether to show additional Section Window") );

        ImGui::SameLine();
        ImGui::SetCursorPosY( backupPosY + cGradientButtonFramePadding * UI::scale() - cCheckboxPadding * UI::scale() );
        if ( UI::checkbox( _tr("Recolored"), &isRecolored_ ) )
            recolorObjectsInScene_( isRecolored_ );
        UI::setTooltipIfHovered( _tr("Give individual colors to objects in Section Window") );

        ImGui::SameLine();
        ImGui::SetCursorPosY( backupPosY + cGradientButtonFramePadding * UI::scale() - cCheckboxPadding * UI::scale() );
        if ( UI::checkbox( _tr("Auto Fit"), &autoFit_ ) && autoFit_ )
            fitFrame_();
        UI::setTooltipIfHovered( _tr("Whether to automatically zoom and pan Section Window to fit current sections") );

        ImGui::PopStyleVar( 2 );

        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { cDefaultItemSpacing * UI::scale(), ImGui::GetStyle().ItemSpacing.y } );
        if ( showDistance_ )
        {
            ImGui::SameLine();
            ImGui::SetCursorPosY( backupPosY );
            if ( UI::button( _tr("Clear Distance") ) )
                showDistance_ = false;
            UI::setTooltipIfHovered( _tr("Remove points with distance measurement from Section Window") );
        }
        ImGui::SameLine();
        ImGui::SetCursorPosY( backupPosY );
        if ( UI::button( _tr("Reset View"), { 90.0f * UI::scale(), 0 } ) )
            resetView_();

        ImGui::PopStyleVar();
    }
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { cDefaultItemSpacing * UI::scale(), cDefaultWindowPaddingY * UI::scale() } );

    if ( RibbonButtonDrawer::CustomCollapsingHeader( _tr("Mouse Controls") ) )
    {
        ImGui::BeginTable( "Mouse hints", 2 );

        ImGui::TableNextColumn();
        UI::inputTextCenteredReadOnly( "##Move3d", "LMB" );
        ImGui::SameLine();
        UI::transparentText( "%s", _tr("Move") );
        ImGui::TableNextColumn();
        UI::transparentText( "%s", _tr("Move section window") );

        ImGui::TableNextColumn();
        UI::inputTextCenteredReadOnly( "+", ShortcutManager::getModifierString( getGlfwModPrimaryCtrl() ) );
        ImGui::SameLine();
        UI::inputTextCenteredReadOnly( "##Pick", "LMB" );
        ImGui::TableNextColumn();
        UI::transparentText( "%s", _tr("Pick point on section window") );

        ImGui::TableNextColumn();
        UI::inputTextCenteredReadOnly( "##Move2d", "RMB" );
        ImGui::SameLine();
        UI::transparentText( "%s", _tr("Move") );
        ImGui::TableNextColumn();
        UI::transparentText( "%s", _tr("Move section inside section window") );

        ImGui::TableNextColumn();
        UI::inputTextCenteredReadOnly( "##Zoom", "Scroll Wheel" );
        ImGui::TableNextColumn();
        UI::transparentText( "%s", _tr("Zoom section inside section window") );

        ImGui::EndTable();
    }

    ImGui::PopStyleVar( 2 );
}

void SectionPlugin::visuallyClipAllObjectsByPlane_( bool clip )
{
    if ( clip )
    {
        // ObjectSelectivityType::Selectable and not ObjectSelectivityType::Any not to clip our own plane with borders
        for ( auto& obj : SceneCache::getAllObjects<VisualObject, ObjectSelectivityType::Selectable>() )
        {
            obj->setVisualizeProperty( true, VisualizeMaskType::ClippedByPlane, ViewportMask::all() );
            clippedByPlaneObjs_.insert( std::move( obj ) );
        }
        return;
    }

    // we need to disable clipping even for objects moved from scene into HistoryStore
    for ( auto it = clippedByPlaneObjs_.begin(); it != clippedByPlaneObjs_.end(); it = clippedByPlaneObjs_.erase( it ) )
        (*it)->setVisualizeProperty( false, VisualizeMaskType::ClippedByPlane, ViewportMask::all() );
}

void SectionPlugin::filterNewColorsMap_()
{
    for ( auto it = newColors_.begin(); it != newColors_.end(); )
    {
        auto obj = it->first.lock();
        if ( !obj || !obj->isAncestor( &SceneRoot::get() ) )
        {
            --numTakenColors_[it->second.id];
            it = newColors_.erase( it );
        }
        else
            ++it;
    }
}

void SectionPlugin::recolorObjectsInScene_( bool recolor )
{
    if ( recolor && recoloringAffectScene_ )
    {
        for ( int i = 0; i < objects_.size(); ++i )
        {
            objects_[i]->setFrontColor( recolorFunction( objects_[i], i ), true );
        }
    }
    else
        restoreColors_();
}

void SectionPlugin::restoreColors_()
{
    for ( int i = 0; i < objects_.size(); ++i )
    {
        objects_[i]->setFrontColor( backupColors_[i], true );
    }
}

bool SectionPlugin::onEnable_()
{
    if ( sectionScale_ <= 0 )
    {
        sectionScale_ = std::min( viewer->framebufferSize.x * 0.2f, ( viewer->framebufferSize.y - menuHeight ) * 0.75f ); // TODO replace to Menu::getHeight()
        const auto halfWindowSize = ( sectionScale_ + padding ) * 0.5f;
        sectionPos_ = Vector2f( halfWindowSize, viewer->framebufferSize.y - halfWindowSize );
    }

    if ( showSelectedOnlyInSectionWindow_ )
        objects_ = SceneCache::getAllObjects<VisualObject, ObjectSelectivityType::Selected>();
    else
        objects_ = SceneCache::getAllObjects<VisualObject, ObjectSelectivityType::Selectable>();

    Box3f box = Box3f();
    xfChangedConnections_.reserve( objects_.size() );
    dataChangedConnections_.reserve( objects_.size() );

    auto updateSectionsCb = [this] ()
    {
        //must be before updateSections_()
        lastPlaneTransform_ = planeWidget_.getPlaneObject()->xf() * AffineXf3f::linear( Matrix3f::scale( 1.0f / planeWidget_.box().diagonal() ) );;

        updateSections_();
        for ( auto& vp : viewer->viewport_list )
            vp.setClippingPlane( -planeWidget_.getPlane() );
        visuallyClipAllObjectsByPlane_( clipObjects_ );
        if ( autoFit_ )
            fitFrame_();
    };
    auto updateXfCb = [this, updateSectionsCb] ()
    {
        updateXfs_();
        if ( planeWidget_.getPlaneObject() )
        {
            updateSectionsCb();
        }

    };
    for ( const auto& i : objects_ )
    {
        if ( i )
            box.include( i->getWorldBox() );

        auto updateXfCb1 = [updateXfCb] ( uint32_t ) { updateXfCb(); };
        xfChangedConnections_.push_back( i->worldXfChangedSignal.connect( updateXfCb ) );
        if ( auto meshObj = i->asType<ObjectMesh>() )
            dataChangedConnections_.push_back( meshObj->meshChangedSignal.connect( updateXfCb1 ) );
        if ( auto pointsObj = i->asType<ObjectPoints>() )
            dataChangedConnections_.push_back( pointsObj->pointsChangedSignal.connect( updateXfCb1 ) );
        if ( auto linesObj = i->asType<ObjectLines>() )
            dataChangedConnections_.push_back( linesObj->linesChangedSignal.connect( updateXfCb1 ) );
    }
    if ( !box.valid() )
    {
        box = getViewerInstance().viewport().getSceneBox();
        if ( !box.valid() )
            box = Box3f::fromMinAndSize( Vector3f(), Vector3f( 1, 1, 1 ) );
    }

    planeWidget_.connect( &getViewerInstance(), 10, boost::signals2::at_front );
    planeWidget_.setOnPlaneUpdateCallback( updateSectionsCb );
    planeWidget_.setLocalMode( true );
    planeWidget_.setShowPlaneByDefault( showPlaneByDefault_ );
    // updateXfs_() must be called before planeWidget_.updatePlane()
    updateXfs_();
    
    if ( planeWidget_.getPlane().n.lengthSq() > 0.5f )
    {
        // Sergey does not want to see old plane, if old objects were deleted from the scene (but they can be present in undo)
        bool restoreOldPlane = false;
        for ( const auto & old : oldObjects_ )
        {
            auto o = old.lock();
            if ( !o )
                continue;
            if ( o->isAncestor( &SceneRoot::get() ) )
            {
                restoreOldPlane = true;
                break;
            }
        }
        if ( restoreOldPlane )
        {
            planeWidget_.definePlane();
            planeWidget_.updatePlane( planeWidget_.getPlane() );
        }
    }
    oldObjects_.clear();

    setupFrameBorder();

    auto objectsVoxel = SceneCache::getAllObjects<ObjectVoxels, ObjectSelectivityType::Selectable>();
    for ( const auto& objV : objectsVoxel )
        isoChangeConnections_.push_back( objV->isoSurfaceChangedSignal.connect( updateXfCb ) );

    backupColors_.resize( objects_.size() );
    for ( int i = 0; i < objects_.size(); ++i )
    {
        backupColors_[i] = objects_[i]->getFrontColor( true );
    }

    recolorObjectsInScene_( isRecolored_ );

    return true;
}

bool SectionPlugin::onDisable_()
{
    restoreColors_();
    backupColors_.clear();
    filterNewColorsMap_(); // remove spoiled objects from newColors_, but keep all "alive" objects stored

    for ( const auto& connection : isoChangeConnections_ )
        connection.disconnect();
    isoChangeConnections_.clear();

    objectsWorldXf_.clear();

    storedPolylines_.clear();
    drawPolylines_.clear();
    polylinesColors_.clear();
    polylineReColors_.clear();
    sectionedObjects_.clear();

    storedPoints_.clear();
    drawPoints_.clear();
    pointsColors_.clear();
    pointsReColors_.clear();

    storedSegments_.clear();
    drawSegments_.clear();
    segmentsColors_.clear();
    segmentsReColors_.clear();

    sectionedNameColors_.clear();
    parentObjects_.clear();
    objectSectionColors_.clear();

    pickFirst_ = true;
    showDistance_ = false;

    if ( auto planeObj = planeWidget_.getPlaneObject() )
        showPlaneByDefault_ = planeObj->isVisible();
    planeWidget_.disconnect();
    planeWidget_.setOnPlaneUpdateCallback( nullptr );
    planeWidget_.undefinePlane();

    visuallyClipAllObjectsByPlane_( false );
    if ( frameBorder_ )
        frameBorder_->detachFromParent();
    frameBorder_.reset();

    oldObjects_.clear();
    oldObjects_.reserve( objects_.size() );
    for ( const auto& o : objects_ )
        oldObjects_.push_back( o );
    objects_.clear();

    for ( auto& connection : xfChangedConnections_ )
        connection.disconnect();
    xfChangedConnections_.clear();

    for ( auto& connection : dataChangedConnections_ )
        connection.disconnect();
    dataChangedConnections_.clear();

    return true;
}

void SectionPlugin::preDraw_()
{
    if ( !animation_ || !planeWidget_.getPlaneObject() )
        return;

    auto d = ImGui::GetIO().DeltaTime * animationSpeed_;

    auto plane = planeWidget_.getPlane();

    const auto drange = getTouchPlanes( allObjectsWorldBox_, plane.n );
    if ( d > 0 && plane.d + d > drange.max )
    {
        if ( autoRepeat_ )
            d = drange.min - plane.d;
        else
        {
            animation_ = false;
            return;
        }
    }
    else if ( d < 0 && plane.d + d < drange.min )
    {
        if ( autoRepeat_ )
            d = drange.max - plane.d;
        else
        {
            animation_ = false;
            return;
        }
    }

    plane.d += d;
    planeWidget_.updatePlane( plane, false );

    planeWidget_.setLocalShift( planeWidget_.getLocalShift() + d );
    incrementForceRedrawFrames();
}

void SectionPlugin::updateXfs_()
{
    objectsWorldXf_.resize( objects_.size() );
    allObjectsWorldBox_ = {};
    for ( int i = 0; i < objects_.size(); ++i )
    {
        auto& obj = objects_[i];
        auto& xf = objectsWorldXf_[i];
        xf = obj->worldXf();
        auto box = obj->getWorldBox();
        if ( box.valid() )
        {
            allObjectsWorldBox_.include( box );
        }
    }

    if ( !allObjectsWorldBox_.valid() )
    {
        allObjectsWorldBox_ = getViewerInstance().viewport().getSceneBox();
        if ( !allObjectsWorldBox_.valid() )
            allObjectsWorldBox_ = Box3f::fromMinAndSize( Vector3f(), Vector3f( 1, 1, 1 ) );
    }
    assert( allObjectsWorldBox_.valid() );
    planeWidget_.updateBox( allObjectsWorldBox_ );
}

void SectionPlugin::updateSections_()
{
    MR_TIMER;
    std::vector<std::variant<PlaneSections, std::vector<VertId>, std::vector<EdgeSegment>>> sectionsPerObj( objects_.size() );
    const auto plane = planeWidget_.getPlane();
    const float dragspeed = planeWidget_.box().diagonal() * 1e-3f;

    ParallelFor( objects_, [&]( size_t i )
    {
        const auto iPlane = invTransformed( plane, objectsWorldXf_[i] ).normalized();
        if ( auto objMesh = objects_[i]->asType<ObjectMeshHolder>(); objMesh && objMesh->meshPtr() )
            sectionsPerObj[i] = extractPlaneSections( *objMesh->meshPtr(), iPlane );
        else if ( auto objPoints = objects_[i]->asType<ObjectPointsHolder>() )
        {
            const auto& points = objPoints->pointCloudPtr()->points;
            const auto& validPoints = objPoints->pointCloudPtr()->validPoints;
            VertBitSet vertsOnPlaneSet( validPoints.size() );
            const auto step = objPoints->getRenderDiscretization();
            BitSetParallelFor( validPoints, [&] ( VertId v )
            {
                if ( (int)v % step )
                    return; // skip points not rendered in 3D
                if ( fabs( iPlane.distance( points[v] ) ) < dragspeed )
                    vertsOnPlaneSet.set( v );
            } );

            std::vector<VertId> vertsOnPlane;
            for ( VertId v : vertsOnPlaneSet )
                vertsOnPlane.push_back( v );

            sectionsPerObj[i] = std::move( vertsOnPlane );
        }
        else if ( auto objLines = objects_[i]->asType<ObjectLinesHolder>() )
        {
            sectionsPerObj[i] = extractSectionsFromPolyline( *objLines->polylinePtr(), iPlane, dragspeed );
        }
    } );

    const auto world2Plane = ( planeWidget_.getPlaneObject()->xf() ).inverse();
    storedPoints_.clear();
    drawPoints_.clear();
    pointsColors_.clear();
    pointsReColors_.clear();

    storedSegments_.clear();
    drawSegments_.clear();
    segmentsColors_.clear();
    segmentsReColors_.clear();

    storedPolylines_.clear();
    polylinesColors_.clear();
    polylineReColors_.clear();
    sectionedObjects_.clear();
    sectionedNameColors_.clear();
    objectSectionColors_.clear();
    parentObjects_.clear();

    for ( int s = 0; s < objects_.size(); ++s )
    {
        const auto& color = backupColors_[s];
        const auto obj2Plane = world2Plane * objectsWorldXf_[s];
        const Color tempColor = recolorFunction( objects_[s], s );
        objectSectionColors_.push_back( tempColor );
        const auto uColor = tempColor.getUInt32();

        if ( auto objPoints = std::dynamic_pointer_cast<ObjectPoints>( objects_[s] ) )
        {
            const auto& section = std::get<std::vector<VertId>>( sectionsPerObj[s] );
            if ( !section.empty() )
            {
                sectionedObjects_.push_back( objPoints );
                sectionedNameColors_.push_back( uColor );
                pointsColors_.push_back( uColor );
                pointsReColors_.push_back( uColor );
                parentObjects_.push_back( s );
                auto& storedPointsVec = storedPoints_.emplace_back();
                storedPointsVec.resize( section.size() );
                ParallelFor( section, [&] ( const size_t i )
                {
                    Vector3f p = obj2Plane( objPoints->pointCloudPtr()->points[section[i]] );
                    storedPointsVec[i] = ImVec2( p.x, -p.y );
                } );
            }
        }
        if ( auto objLines = std::dynamic_pointer_cast< ObjectLines >(objects_[s]) )
        {
            const auto& section = std::get<std::vector<EdgeSegment>>( sectionsPerObj[s] );
            if ( !section.empty() )
            {
                sectionedObjects_.push_back( objLines );
                sectionedNameColors_.push_back( uColor );
                segmentsColors_.push_back( uColor );
                segmentsReColors_.push_back( uColor );
                parentObjects_.push_back( s );
                auto& storedSegmentsVec = storedSegments_.emplace_back();
                storedSegmentsVec.resize( section.size() );
                ParallelFor( section, [&] ( size_t i )
                {
                    Vector3f p = obj2Plane( objLines->polylinePtr()->edgePoint( section[i].edgePointA() ) );
                    storedSegmentsVec[i].x = p.x;
                    storedSegmentsVec[i].y = -p.y;
                    p = obj2Plane( objLines->polylinePtr()->edgePoint( section[i].edgePointB() ) );
                    storedSegmentsVec[i].z = p.x;
                    storedSegmentsVec[i].w = -p.y;
                } );
            }
        }
        if ( !objects_[s]->asType<ObjectMeshHolder>() )
            continue;

        auto objMesh = std::static_pointer_cast<ObjectMeshHolder>( objects_[s] );
        const auto& sections = std::get<PlaneSections>( sectionsPerObj[s] );
        const auto& mesh = *objMesh->meshPtr();

        if ( !sections.empty() )
        {
            sectionedObjects_.push_back( objMesh );
            sectionedNameColors_.push_back( uColor );
        }
        for ( const auto& section : sections )
        {
            polylinesColors_.push_back( color.getUInt32() );
            polylineReColors_.push_back( uColor );
            parentObjects_.push_back( s );

            auto& polyline = storedPolylines_.emplace_back();
            polyline.resize( section.size() );
            ParallelFor( polyline, [&]( size_t i )
            {
                Vector3f p = obj2Plane( mesh.edgePoint( section[i] ) );
                polyline[i] = ImVec2( p.x, -p.y );
            } );
        }
    }

    updatePolylines_();
    updatePoints_();
    updateSegments_();
}

void SectionPlugin::updatePoints_()
{
    MR_TIMER;
    drawPoints_ = storedPoints_;
    for ( auto& pointVec : drawPoints_ )
    {
        ParallelFor( pointVec, [&pointVec, s = sectionScale_ * addSectionScale_, x0 = sectionPos_.x - addSectionPos_.x, y0 = sectionPos_.y + addSectionPos_.y] ( size_t i )
        {
            pointVec[i] = { x0 - pointVec[i].x * s,
                            y0 + pointVec[i].y * s };
        } );
    }
}

void SectionPlugin::updateSegments_()
{
    MR_TIMER;
    drawSegments_ = storedSegments_;
    for ( auto& segmentVec : drawSegments_ )
    {
        ParallelFor( segmentVec, [&segmentVec, s = sectionScale_ * addSectionScale_, x0 = sectionPos_.x - addSectionPos_.x, y0 = sectionPos_.y + addSectionPos_.y] ( size_t i )
        {
            segmentVec[i].x = x0 - segmentVec[i].x * s;
            segmentVec[i].y = y0 + segmentVec[i].y * s;
            segmentVec[i].z = x0 - segmentVec[i].z * s;
            segmentVec[i].w = y0 + segmentVec[i].w * s;
        } );
    }
}

void SectionPlugin::updatePolylines_()
{
    MR_TIMER;
    drawPolylines_ = storedPolylines_;
    for ( auto& polyline : drawPolylines_ )
    {
        ParallelFor( polyline, [&polyline, s = sectionScale_ * addSectionScale_, x0 = sectionPos_.x - addSectionPos_.x, y0 = sectionPos_.y + addSectionPos_.y] ( size_t i )
        {
            polyline[i] = { x0 - polyline[i].x * s,
                            y0 + polyline[i].y * s };
        } );
    }

    drawPolylines_.push_back( { ImVec2( 0.5f, 0.5f ),ImVec2( 0.5f, -0.5f ),ImVec2( -0.5f, -0.5f ),ImVec2( -0.5f, 0.5f ),ImVec2( 0.5f, 0.5f ) } );
    polylinesColors_.push_back( Color::white().getUInt32() );
    polylineReColors_.push_back( Color::white().getUInt32() );
    auto& polyline = drawPolylines_.back();
    for ( auto& seg : polyline )
    {
        seg = sectionPos_ + Vector2f( seg ) * sectionScale_;
    }
    updateFrameBorder();
}

void SectionPlugin::setupFrameBorder()
{
    frameBorder_ = std::make_shared<ObjectLines>();
    frameBorder_->setName( "FrameBorderClipPlugin" );
    frameBorder_->setAncillary( true );
    const Polyline3 polyline( {
        Vector3f(  0.5f,  0.5f, 0.0f ),
        Vector3f(  0.5f, -0.5f, 0.0f ),
        Vector3f( -0.5f, -0.5f, 0.0f ),
        Vector3f( -0.5f,  0.5f, 0.0f ),
        Vector3f(  0.5f,  0.5f, 0.0f )
    } );
    frameBorder_->setPolyline( std::make_shared<Polyline3>( polyline ) );
    frameBorder_->setLinesColorMap( UndirectedEdgeColors{ 8, Color::yellow() } );
    frameBorder_->setColoringType( ColoringType::LinesColorMap );
    frameBorder_->setVisible( false );

    SceneRoot::get().addChild( frameBorder_ );
    updateFrameBorder();
}

void SectionPlugin::updateFrameBorder()
{
    if ( !planeWidget_.box().valid() || !frameBorder_ )
        return;

    const AffineXf3f addSectionScale = AffineXf3f::linear( Matrix3f::scale( 1.f / addSectionScale_ ) );
    const AffineXf3f sectionShift = AffineXf3f::translation( { -addSectionPos_.x / sectionScale_, addSectionPos_.y / sectionScale_, 0.f } );
    const AffineXf3f boxScale = AffineXf3f::linear( Matrix3f::scale( planeWidget_.box().diagonal() ) );
    frameBorder_->setXf( lastPlaneTransform_ * boxScale * addSectionScale * sectionShift );

    if ( planeWidget_.getPlaneObject() )
        frameBorder_->setVisible( true );
}

void SectionPlugin::drawSections_()
{
    MR_TIMER;
    auto drawList = ImGui::GetWindowDrawList();
    // ImDrawListFlags_AntiAliasedFill makes AddCircleFilled much faster
    UI::Disabler disableAntialiasing( *drawList, ~( ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill ) );

    const auto& colors = isRecolored_ ? polylineReColors_ : polylinesColors_;

    for ( int i = 0; i < drawPolylines_.size(); ++i )
        drawList->AddPolyline( drawPolylines_[i].data(), ( int ) drawPolylines_[i].size(), colors[i], 0, sectionLinesWidth * UI::scale() );

    const auto& pointColors = isRecolored_ ? pointsReColors_ : pointsColors_;
    const float circleRadius = sectionPointsSize * UI::scale() * 0.5f;
    for ( int i = 0; i < drawPoints_.size(); ++i )
    {
        for ( const auto& p : drawPoints_[i] )
        {
            drawList->AddCircleFilled( p, circleRadius, pointColors[i] );
        }
    }

    const auto& segmentColors = isRecolored_ ? segmentsReColors_ : segmentsColors_;
    for ( int i = 0; i < drawSegments_.size(); ++i )
    {
        for ( const auto& p : drawSegments_[i] )
        {
            drawList->AddLine( { p.x, p.y }, { p.z, p.w }, segmentColors[i], sectionLinesWidth * UI::scale() );
        }
    }
}

void SectionPlugin::pickDistancePoint_( Vector2f pick )
{
    const float scale = sectionScale_ * addSectionScale_;
    auto newPt = ( pick - sectionPos_) / scale;
    newPt.x += addSectionPos_.x / scale;
    newPt.y -= addSectionPos_.y / scale;

    if ( pickFirst_ )
        distancePoint1_ = newPt;
    else
        distancePoint2_ = newPt;

    pickFirst_ = !pickFirst_;
    showDistance_ = true;
}

void SectionPlugin::drawDistance_()
{
    if ( !showDistance_ )
        return;

    auto col = recolorFunction( {}, -1 ).getUInt32();
    auto drawList = ImGui::GetWindowDrawList();

    auto realP1 = sectionPos_;
    realP1.x -= addSectionPos_.x;
    realP1.y += addSectionPos_.y;
    auto realP2 = realP1;
    realP1 += distancePoint1_ * sectionScale_ * addSectionScale_;
    realP2 += distancePoint2_ * sectionScale_ * addSectionScale_;

    drawList->AddCircleFilled( realP1, sectionPointsSize * UI::scale() * 0.5f, col );
    if ( pickFirst_ )
    {
        float dist = sqrt( sqr( distancePoint1_.x - distancePoint2_.x ) + sqr( distancePoint1_.y - distancePoint2_.y ) );
        dist *= ( planeWidget_.box().diagonal() );
        std::string distStr = std::to_string( dist );
        drawList->AddCircleFilled( realP2, sectionPointsSize * UI::scale() * 0.5f, col );
        drawList->AddLine( realP1, realP2, col, sectionLinesWidth * UI::scale() );
        drawList->AddText( ImVec2( realP1.x * 0.5f + realP2.x * 0.5f,
                                   realP1.y * 0.5f + realP2.y * 0.5f ), col,
                           distStr.c_str() );
    }
}

void SectionPlugin::resetView_()
{
    addSectionPos_ = ImVec2( 0, 0 );
    addSectionScale_ = 1.0f;
    updatePolylines_();
    updatePoints_();
    updateSegments_();
}

void SectionPlugin::fitFrame_()
{
    if ( storedPolylines_.empty() && storedPoints_.empty() )
        return;

    Box3f frameBox;
    for ( const auto& polyline : storedPolylines_ )
        for ( const auto& point : polyline )
            frameBox.include( Vector3f( point.x, point.y, 0.f ) );

    for ( const auto& pointVec : storedPoints_ )
        for ( const auto& point : pointVec )
            frameBox.include( Vector3f( point.x, point.y, 0.f ) );

    if ( frameBox.valid() )
    {
        auto diagonal = frameBox.diagonal();
        if ( diagonal != 0 )
            addSectionScale_ = 1.f / diagonal;
        else
            addSectionScale_ = 1.f;
        addSectionPos_ = ImVec2( -frameBox.center().x * sectionScale_ * addSectionScale_, -frameBox.center().y * sectionScale_ * addSectionScale_ );
    }
    else
        resetView_();

    updatePolylines_();
    updatePoints_();
    updateSegments_();
}

void SectionPlugin::drawSectionWindow_()
{
    auto scaleBackUp = sectionScale_;
    auto posBackUp = sectionPos_;
    auto addPosBackUp = addSectionPos_;
    auto addScaleBackUp = addSectionScale_;
    sectionPos_.x -= ( sectionScale_ + padding ) * 0.5f;
    sectionPos_.y -= ( sectionScale_ + padding ) * 0.5f;
    ImGui::SetNextWindowPos( sectionPos_ , ImGuiCond_Appearing );
    ImVec2 sectionWindowSize{ sectionScale_ + padding, sectionScale_ + padding };
    ImGui::SetNextWindowSize( sectionWindowSize, ImGuiCond_Appearing );
    ImGui::SetNextWindowSizeConstraints( { viewer->framebufferSize.x * 0.2f, viewer->framebufferSize.y * 0.2f },
                                         { float( viewer->framebufferSize.x ), float( viewer->framebufferSize.y ) }, &resizeCallback_, ( void* ) this );
    const auto ctx = ImGui::GetCurrentContext();
    if ( ctx && ctx->IO.MouseClickedCount[0] == 2 )
        ctx->IO.MouseClickedCount[0] = 1; // prevent double-click on the corner to change window size
    ImGui::Begin( "Section Window", &dialogIsOpen_, ImGuiWindowFlags_NoTitleBar );
    sectionPos_ = ImGui::GetWindowPos();
    sectionPos_.x += ( sectionScale_ + padding ) * 0.5f;
    sectionPos_.y += ( sectionScale_ + padding ) * 0.5f;
    auto currSize = ImGui::GetWindowSize();
    if ( currSize.x >= sectionScale_ + padding && currSize.y >= sectionScale_ + padding )
        sectionScale_ = std::max( currSize.x, currSize.y ) - padding;
    else if ( currSize.x <= sectionScale_ + padding && currSize.y <= sectionScale_ + padding )
        sectionScale_ = std::min( currSize.x, currSize.y ) - padding;
    addSectionPos_.x = addSectionPos_.x / scaleBackUp * sectionScale_;
    addSectionPos_.y = addSectionPos_.y / scaleBackUp * sectionScale_;

    if ( ImGui::IsWindowHovered() )
    {
        if ( ImGui::GetIO().MouseClicked[0] && ImGui::IsKeyDown( UI::getImGuiModPrimaryCtrl() ) )
            pickDistancePoint_( ImGui::GetMousePos() );
        if ( ImGui::GetIO().MouseDown[1] )
        {
            auto addPos = ImGui::GetIO().MouseDelta;
            addSectionPos_.x -= addPos.x;
            addSectionPos_.y += addPos.y;
        }
        float scroll = ImGui::GetIO().MouseWheel;
        if ( std::abs( scroll ) > 0.0f )
        {
            auto center = sectionPos_; center.x -= addSectionPos_.x; center.y += addSectionPos_.y;
            auto currPos = ImGui::GetIO().MousePos;
            auto delta = center; delta.x -= currPos.x; delta.y -= currPos.y;
            auto delta2 = delta / ( /*sectionScale_ * */addSectionScale_ );
            addSectionScale_ *= ( 1.0f + 0.07f * scroll );
            delta2 *= addSectionScale_;

            addSectionPos_.x -= ( delta2.x - delta.x ); addSectionPos_.y += ( delta2.y - delta.y );
        }
    }

    if ( scaleBackUp != sectionScale_ || posBackUp.x != sectionPos_.x || posBackUp.y != sectionPos_.y ||
         addPosBackUp.x != addSectionPos_.x || addPosBackUp.y != addSectionPos_.y || addSectionScale_ != addScaleBackUp )
    {
        updatePolylines_();
        updatePoints_();
        updateSegments_();
    }

    drawSections_();
    drawDistance_();

    if ( isRecolored_ )
    {
        auto drawList = ImGui::GetWindowDrawList();
        const float yShift = ImGui::GetTextLineHeight() / 2.f;
        const float xShift = 4;
        const float length = 25.f;

        constexpr int cMaxNameLength = 20;
        for ( size_t i = 0; i < sectionedObjects_.size(); ++i )
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            drawList->AddLine( ImVec2( p.x + xShift, p.y + yShift ), ImVec2( p.x + xShift + length, p.y + yShift ), sectionedNameColors_[i], sectionLinesWidth * UI::scale() );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + 2 * xShift + length );

            if ( sectionedObjects_[i]->name().size() <= cMaxNameLength )
            {
                ImGui::Text( "%s", sectionedObjects_[i]->name().c_str() );
            }
            else
            {
// overcome false -Warray-bounds / -Wstringop-overflow in GCC on the std::string move inside operator+ (small-string-optimization buffer)
#if defined( __GNUC__ ) && !defined( __clang__ ) && __GNUC__ >= 12
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
                auto shortStr = sectionedObjects_[i]->name().substr( 0, cMaxNameLength - 3 ) + "...";
#if defined( __GNUC__ ) && !defined( __clang__ ) && __GNUC__ >= 12
#pragma GCC diagnostic pop
#endif
                ImGui::Text( "%s", shortStr.c_str() );
                UI::setTooltipIfHovered( sectionedObjects_[i]->name() );
            }
        }
    }

    ImGui::End();
}

void SectionPlugin::resizeCallback_( ImGuiSizeCallbackData* data )
{
    auto plugin = ( SectionPlugin* ) data->UserData;
    if ( !plugin || !plugin->isActive() )
        return;

    if ( data->DesiredSize.x == data->CurrentSize.x && data->DesiredSize.y == data->CurrentSize.y )
        return;

    auto diffX = data->DesiredSize.x - data->CurrentSize.x;
    auto diffY = data->DesiredSize.y - data->CurrentSize.y;

    auto cursorType = ImGui::GetCurrentContext()->MouseCursor;
    if ( cursorType == ImGuiMouseCursor_ResizeEW || cursorType == ImGuiMouseCursor_ResizeNS )
    {
        diffX = std::abs( diffX );
        diffY = std::abs( diffY );
    }

    if ( diffY < diffX )
        data->DesiredSize.y = std::round( data->DesiredSize.x );
    else
        data->DesiredSize.x = std::round( data->DesiredSize.y );
}

MR_REGISTER_RIBBON_ITEM( SectionPlugin )

}
