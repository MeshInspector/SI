#pragma once

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRColor.h"
#include "MRMesh/MREdgePoint.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRViewer/MRViewerEventsListener.h"

#include <functional>
#include <memory>
#include <optional>

namespace MR
{
class PickPointManager;
} // namespace MR

// Key points of a closed cutting line on a gingiva scan, edited with the contour widget, and the shortest path through
// them. A click with A held adds a point to the closed line, into the stretch it is nearest.
class TrimlineKeyPointsEditor : public MR::MultiListener<MR::MouseDownListener>
{
public:
    struct Params
    {
        MR::VertBitSet forbiddenVerts; // a key point dropped here moves to the nearest vertex outside
        MR::FaceBitSet forbiddenFaces; // the line keeps off these
        float lineWidth = 3.f;
        MR::Color lineColor = MR::Color::black();
        std::function<void( const std::vector<MR::VertId>& keyVerts )> onKeyVertsChanged;
        std::function<void()>
            onPointGrabbed; // before the point is moved; onKeyVertsChanged follows once it is put down
    };

    ~TrimlineKeyPointsEditor();

    // Shows the key points and the line through them; fewer than three points are left open for more to be added.
    void start( const std::shared_ptr<MR::ObjectMesh>& gingivaScan, std::vector<MR::VertId> keyVerts, Params params );
    void stop();
private:
    virtual bool onMouseDown_( MR::MouseButton button, int modifiers ) override;
    // Before the key point that ends the stretch of the line the point lies least out of the way of.
    size_t insertIndexFor_( const MR::Vector3f& point ) const;

    // A moved or added point is moved off the forbidden verts; a move the line cannot close through is undone.
    void onPointPlaced_( const int widgetIndex, const bool undoIfLineBreaks );
    void onPointRemoved_();
    bool canRemovePoint_( const int widgetIndex );

    // The key points as the widget has them, without the closing repeat; nothing when one is off the vertices.
    std::optional<std::vector<MR::VertId>> readWidgetVerts_();
    bool isWidgetClosed_() const;
    size_t keyIndexOfWidget_( const int widgetIndex );
    // Puts the point on the vertex, and the closing repeat of the first point along with it.
    void placeWidgetPoint_( const int widgetIndex, const MR::VertId v );
    MR::VertId moveOffForbiddenVerts_( const MR::VertId v ) const;

    MR::SurfacePath computePath_( const std::vector<MR::VertId>& keyVerts, const MR::FaceBitSet& keptOffFaces ) const;
    void showPath_( const MR::SurfacePath& path );
    void forgetRemovalCheck_();
    void notifyKeyVertsChanged_();
    void clearWidget_();

    std::shared_ptr<MR::ObjectMesh> gingivaScan_;
    std::vector<MR::VertId> keyVerts_;
    Params params_;
    MR::FaceBitSet allowedFaces_; // the faces none of whose vertices is forbidden

    // the line checked when a point was about to be removed, kept for the removal that follows
    std::vector<MR::VertId> checkedRemainingVerts_;
    MR::SurfacePath checkedRemainingPath_;

    std::shared_ptr<MR::PickPointManager> pickPointManager_;
    std::shared_ptr<MR::ObjectLines> lineVisual_;
    bool changingWidget_ = false;
};
