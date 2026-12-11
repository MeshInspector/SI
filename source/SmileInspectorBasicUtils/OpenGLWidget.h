#pragma once

#include "MRViewer/MRViewerPlugin.h"

class Shader;
class OpenGLWidget : public MR::ViewerPlugin
{
public:
    OpenGLWidget();

    virtual void init( MR::Viewer* viewer ) override;
    virtual void shutdown() override;
    static bool isOldGl();

    unsigned int getShaderId( const std::string& fragmentShader );
private:
    std::unordered_map<std::string, std::unique_ptr<Shader>> shaders_;
};
