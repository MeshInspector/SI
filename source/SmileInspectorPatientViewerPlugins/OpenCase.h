#pragma once
#include "exports.h"

#include "MRViewer/MRViewerPlugin.h"

class OpenCase : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    OpenCase();
    virtual ~OpenCase();

    PATIENTVIEWERPLUGINS_API static OpenCase* instance();

    // MR::ViewerPlugin overrides
    void init( MR::Viewer* viewer_ ) override;
    void shutdown() override;
private:
    void setTokenAndOpenCase_( const std::string& token, const std::string& cloudId, const std::string& revisionUid );
    // MR::PreDrawListener overrides
    virtual void preDraw_() override;

    void downloadCaseFile_( const std::string& cloudId, const std::string& revisionUid );
    void reportOpenError_( const std::string& error );

    bool initializeApp_ = false;
};
