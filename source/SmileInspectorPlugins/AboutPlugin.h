#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRViewer/MRStatePlugin.h"

// Initially it is a copy of MR::AboutItem
class AboutPlugin : public SmileListenerNoBlockingPlugin<> // public MR::StatePlugin
{
public:
    AboutPlugin();
    virtual ~AboutPlugin();

    virtual void drawDialog( ImGuiContext* ) override;

    SMILEINSPECTORPLUGINS_API static AboutPlugin* instance();
private:
    bool inited_ = false;
    virtual bool onSmilePluginEnable_() override;

    const std::vector<std::vector<std::string>> thirdpartyInfo_ = {
#if defined( __EMSCRIPTEN__ )
        { "Emscripten", "a complete compiler toolchain to WebAssembly", "https://emscripten.org" },
#endif
        { "Boost C++ Libraries", "free peer-reviewed portable C++ source libraries", "https://www.boost.org" },
        { "Blosc", "a blocking, shuffling and lossless compression library", "https://www.blosc.org/" },
#if !defined( __EMSCRIPTEN__ )
        { "clip", "cross-platform C++ library to copy/paste clipboard content", "https://github.com/dacap/clip" },
#endif
        { "Curl for People", "a simple wrapper around libcurl", "https://github.com/libcpr/cpr" },
        { "Dear ImGui", "a bloat-free graphical user interface library for C++", "https://github.com/ocornut/imgui" },
        { "Eigen", "a C++ template library for linear algebra", "https://eigen.tuxfamily.org" },
        { "FreeType", "a freely available software library to render fonts", "https://freetype.org/" },
        { "GDCM", "C++ library dedicated to reading/parsing and writing DICOM medical files",
          "http://gdcm.sourceforge.net/" },
        { "GLAD", "GL/GLES/EGL/GLX/WGL Loader-Generator based on the official specs",
          "https://github.com/Dav1dde/glad" },
        { "GLFW", "library for OpenGL, OpenGL ES and Vulkan development on the desktop", "https://www.glfw.org/" },
        { "Google Test", "C++ testing and mocking framework", "https://github.com/google/googletest" },
        { "fmt", "a library providing a fast and safe alternative to C stdio and C++ iostreams",
          "https://github.com/fmtlib/fmt" },
        { "Haru", "free, cross platform, open source library for generating PDF files", "http://libharu.org/" },
        { "HIDAPI", "simple cross-platform library for communicating with HID devices",
          "https://github.com/libusb/hidapi" },
        { "JsonCpp", "manipulating JSON values, including serialization and deserialization",
          "https://github.com/open-source-parsers/jsoncpp" },
        { "LAZperf", "alternative LAZ implementation for C++ and JavaScript", "https://github.com/hobuinc/laz-perf" },
        { "libE57Format", "library for reading & writing the E57 file format",
          "https://github.com/asmaloney/libE57Format" },
        { "libjpeg-turbo", "JPEG image codec that uses SIMD instructions", "https://libjpeg-turbo.org/" },
        { "libzip", "reading, creating, and modifying zip archives", "https://libzip.org/" },
#if defined( __EMSCRIPTEN__ )
        { "Mbed TLS", "a C library that implements cryptographic primitives", "https://github.com/Mbed-TLS/mbedtls" },
#endif
        { "miniply", "a simple and fast parser for PLY files", "https://github.com/vilya/miniply" },
        { "oneTBB", "simplifies the work of adding parallelism to complex applications",
          "https://github.com/oneapi-src/oneTBB" },
        { "Open CASCADE Technology", "full-scale 3D geometry library", "https://dev.opencascade.org/" },
        { "OpenCTM", "the Open Compressed Triangle Mesh file format", "http://openctm.sourceforge.net/" },
        { "OpenVDB", "efficient manipulation of sparse, time-varying, volumetric data discretized",
          "https://www.openvdb.org/" },
        { "parallel-hashmap", "fast and memory-friendly hashmap and btree containers",
          "https://github.com/greg7mdp/parallel-hashmap" },
        { "spdlog", "very fast, header-only/compiled, C++ logging library", "https://github.com/gabime/spdlog" },
        { "TartanLlama/expected", "implementation of std::expected with functional-style extensions",
          "https://github.com/TartanLlama/expected" },
        { "tiff", "provides support for the Tag Image File Format (TIFF)", "http://www.libtiff.org/" },
        { "TinyGLTF", "header only C++11 glTF 2.0", "https://github.com/syoyo/tinygltf" },
        { "tinyxml2", "an efficient, C++ XML parser", "http://leethomason.github.io/tinyxml2/" },

        // SI own part
        { "magic_enum", "static reflection library for enums ", "https://github.com/Neargye/magic_enum" },
        { "xz", "general-purpose data-compression library", "https://github.com/tukaani-project/xz" },
        { "LunaSVG", "SVG rendering and manipulation library in C++", "https://github.com/sammycage/lunasvg" } };
};
