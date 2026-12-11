#pragma once
#include "exports.h"

constexpr char SingleViewName[] = "Single View";
constexpr char HorizViewName[] = "Horizontal View";
constexpr char VertViewName[] = "Vertical View";
constexpr char QuadViewName[] = "Quad View";

struct MenuProperties
{
    float ribbonHeight = 0.f;
    float leftMenuWidth = 0.f;
    float bottomPanelHeight = 0.f;
    MR::Box2f availableRect; // rect without scene list, top panel and bottom panel
};

COREPLUGINS_API MenuProperties getMenuProperties();

COREPLUGINS_API void drawPluginMenu(
    const std::string& name, const std::function<void()>& implementation, const float menuWidth = 300.0f );

template <class T>
std::shared_ptr<std::shared_ptr<T>> makeAutoDetachObject( std::shared_ptr<T> object = std::make_shared<T>() )
{
    static_assert( std::is_base_of<MR::Object, T>::value, "Class is not a subclass of MR::Object" );
    return std::shared_ptr<std::shared_ptr<T>>(
        new std::shared_ptr<T>( object ),
        []( std::shared_ptr<T>* pointer )
        {
            if ( pointer && *pointer )
            {
                ( *pointer )->detachFromParent();
            }
            delete pointer;
        } );
}

COREPLUGINS_API std::shared_ptr<std::shared_ptr<MR::ObjectMesh>> makeAutoDetachObjectMesh( const MR::Mesh& mesh );
COREPLUGINS_API std::shared_ptr<std::shared_ptr<MR::ObjectLines>> makeAutoDetachObjectLines(
    const std::vector<MR::Vector3f>& points, const bool depthTest = false );

COREPLUGINS_API void singleViewCallback( const MR::ViewportMask vpMask, const MR::ViewportId vpId );
COREPLUGINS_API void doubleVerticalViewCallback( const MR::ViewportMask vpMask, const MR::ViewportId vpId );
COREPLUGINS_API void doubleHorizontalViewCallback( const MR::ViewportMask vpMask, const MR::ViewportId vpId );
COREPLUGINS_API void fourViewCallback( const MR::ViewportMask vpMask, const MR::ViewportId vpId );
COREPLUGINS_API void hexViewCallback( const MR::ViewportMask vpMask, const MR::ViewportId vpId );

COREPLUGINS_API float scaleScreenPoint( const float point );

COREPLUGINS_API ImVec2 transformToScreenCoords( const MR::Viewport& viewport, const MR::Vector3f& point );

COREPLUGINS_API ImVec2 convertToIm( const MR::Vector2f& vec );
COREPLUGINS_API ImVec4 convertToIm( const MR::Vector4f& vec );
COREPLUGINS_API ImVec4 convertToIm( const MR::Color& color );
COREPLUGINS_API ImVec2 addVec( const ImVec2& l, const ImVec2& r );
COREPLUGINS_API ImVec2 minusVec( const ImVec2& l, const ImVec2& r );
COREPLUGINS_API ImVec2 multiplyVec( const ImVec2& l, const ImVec2& r );
COREPLUGINS_API ImVec2 multiplyVecConst( const ImVec2& l, float v );

COREPLUGINS_API inline ImVec2 operator+( const ImVec2& l, const ImVec2& r )
{
    return { l.x + r.x, l.y + r.y };
}

COREPLUGINS_API inline ImVec2 operator-( const ImVec2& l, const ImVec2& r )
{
    return { l.x - r.x, l.y - r.y };
}

COREPLUGINS_API inline ImVec2 operator*( const ImVec2& l, const ImVec2& r )
{
    return { l.x * r.x, l.y * r.y };
}

COREPLUGINS_API inline ImVec2 operator*( const ImVec2& l, float v )
{
    return { l.x * v, l.y * v };
}

COREPLUGINS_API inline ImVec2 operator+( const ImVec2& l, float v )
{
    return { l.x + v, l.y + v };
}

COREPLUGINS_API inline ImVec2 operator-( const ImVec2& l, float v )
{
    return { l.x - v, l.y - v };
}

COREPLUGINS_API inline ImVec2 operator*( float v, const ImVec2& r )
{
    return { v * r.x, v * r.y };
}

COREPLUGINS_API inline bool operator<( const ImVec2& l, const ImVec2& r )
{
    return ( l.x < r.x ) && ( l.y < r.y );
}

COREPLUGINS_API std::vector<MR::VisualObject*> collectPickableObjects(
    const std::set<DataModel::MeshProtectedPropertyType>& availableProtectionTypes,
    const MR::ViewportMask ViewportMask );
COREPLUGINS_API std::vector<MR::VisualObject*> collectPickableObjects(
    const DataModel::MeshProtectedPropertyType protectionType, const MR::ViewportMask ViewportMask );

COREPLUGINS_API bool isShowViewportAxes();
COREPLUGINS_API void setShowViewportAxes( bool on );
COREPLUGINS_API bool isShowViewportLabels();
COREPLUGINS_API void setShowViewportLabels( bool on );
COREPLUGINS_API void drawLabelWithMouseButtonIcon(
    const std::string& text, std::shared_ptr<MR::ImGuiImage> texture, ImDrawList* drawList, const ImVec2& startPos,
    float mouseButtonIconSize, float fontSize );

COREPLUGINS_API bool useDocking();
