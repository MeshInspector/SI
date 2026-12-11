#include "OpenGLWidget.h"

#include "MRViewer/MRCreateShader.h"
#include "MRViewer/MRMeshShader.h"

class Shader
{
public:
    Shader( const std::string& fragmentSource )
    {
        // use default vertex MeshLib shader
        auto vertexShader = MR::getMeshVerticesShader();
        // use custom fragment shader
        auto fragmentShader = loadFromFile( Utils::Platform::resourceDir() / "resource/shaders" / fragmentSource );

        MR::createShader( "", vertexShader, fragmentShader, shaderId_ );
    }

    ~Shader()
    {
        MR::destroyShader( shaderId_ );
        shaderId_ = 0;
    }

    GLuint id() const { return shaderId_; }
private:
    static std::string loadFromFile( const std::filesystem::path& file )
    {
        Logs::info( "Loading shader: {}", PathUtils::pathToString( file ) );
        std::ifstream ifs;
        std::stringstream ss;
        ss << glVersionSelector() << std::endl;
        ifs.open( file );
        if ( ifs.good() )
            ss << ifs.rdbuf();
        else
            Logs::error( "Failed to load shader: {}", PathUtils::pathToString( file ) );

        return ss.str();
    }

    static std::string glVersionSelector()
    {
        if ( OpenGLWidget::isOldGl() )
            return MR_GLSL_VERSION_LINE;

        return "#version 430 core";
    }

    GLuint shaderId_;
};

bool OpenGLWidget::isOldGl()
{
    int major, minor;
    auto window = glfwGetCurrentContext();
    major = glfwGetWindowAttrib( window, GLFW_CONTEXT_VERSION_MAJOR );
    minor = glfwGetWindowAttrib( window, GLFW_CONTEXT_VERSION_MINOR );

    return major < 4 || ( major == 4 && minor < 3 );
}

OpenGLWidget::OpenGLWidget()
{}

void OpenGLWidget::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );

#ifndef EMSCRIPTEN
    if ( MR::Viewer::constInstance()->isGLInitialized() )
        gladLoadGL();
#endif
}

void OpenGLWidget::shutdown()
{
    shaders_.clear();

    MR::ViewerPlugin::shutdown();
}

unsigned int OpenGLWidget::getShaderId( const std::string& fragmentShader )
{
    if ( !MR::Viewer::constInstance()->isGLInitialized() )
        return 0;

    auto key = fragmentShader;
    auto it = shaders_.find( key );

    if ( it == shaders_.end() )
    {
        it = shaders_.emplace_hint( it, key, std::make_unique<Shader>( fragmentShader ) );
    }

    return it->second->id();
}

MRVIEWER_PLUGIN_REGISTRATION( OpenGLWidget );
