#pragma once

#include "DataModelUtils/AttachmentsCorrectness.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRMatrix3.h"
#include "MRViewer/MRViewport.h"

#include <boost/signals2/connection.hpp>

#include <map>
#include <memory>
#include <vector>

namespace DataModel
{
class Attachment;
class JawPair;
} // namespace DataModel

// The outline and the fill of the attachments with a problem: the Attachments dialog's, kept by AppStatePlugin if
// Always
class AttachmentProblemsHighlight
{
public:
    enum class Look
    {
        FillAndOutline,
        FillOnly,
        OutlineOnly,
        Off
    };
    enum class Visibility
    {
        WhileDialogOpen,
        Always
    };

    static AttachmentProblemsHighlight& instance();

    Look look() const { return look_; }
    // a choice of the session: kept until the config changes this very value
    void setLook( Look look );
    Visibility visibility() const { return visibility_; }
    void setVisibility( Visibility visibility );
    // takes the look and the visibility the config gives, if they differ from what it gave last
    void adoptConfigChanges();

    void setDialogOpen( bool open );
    // nobody else draws the highlight now: AppStatePlugin checks the attachments and calls show()
    bool followedByScene() const;
    // set when the scene has to check the attachments anew; reading it clears it
    bool takeRefreshRequest();

    // marks the attachments of these problems, both sides of a pair, as the look says, and unmarks the rest
    void show(
        const std::shared_ptr<DataModel::JawPair>& jawPair,
        const std::vector<AttachmentsCorrectness::Problem>& problems );
    void clear();
    // each frame: the silhouettes follow the camera and the attachments
    void updateOutlines();
private:
    AttachmentProblemsHighlight();

    struct OutlineData
    {
        MR::UndirectedEdgeBitSet creaseEdges;
        bool creaseStale = true;
        MR::Matrix3f cachedLocalLinearA;
        const MR::Mesh* cachedMeshPtr = nullptr;
        boost::signals2::scoped_connection xfConnection;
        boost::signals2::scoped_connection meshConnection;
    };

    bool hasOutline_() const;
    bool hasFill_() const;
    void setOutline_( const std::shared_ptr<DataModel::Attachment>& attachment, bool on );
    void updateOutline_(
        const std::shared_ptr<DataModel::Attachment>& attachment, OutlineData& data, const MR::Viewport& mainViewport );
    void reapply_();

    Look look_ = Look::Off;
    Look configLook_ = Look::Off;
    Visibility visibility_ = Visibility::WhileDialogOpen;
    Visibility configVisibility_ = Visibility::WhileDialogOpen;
    bool dialogOpen_ = false;
    bool refreshRequested_ = false;

    std::weak_ptr<DataModel::JawPair> shownJawPair_;
    std::vector<AttachmentsCorrectness::Problem> shownProblems_;
    std::vector<std::weak_ptr<DataModel::Attachment>> outlinedAttachments_;
    std::map<std::weak_ptr<DataModel::Attachment>, OutlineData, std::owner_less<>> outlineData_;
    bool silhouetteStale_ = false;
    MR::Viewport::Parameters lastCameraParams_;
};
