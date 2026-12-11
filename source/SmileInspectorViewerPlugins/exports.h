#pragma once
#ifdef _WIN32
#ifdef SMILEINSPECTOR_VIEWER_PLUGINS_EXPORTS
#define VIEWERPLUGINS_API __declspec( dllexport )
#else
#define VIEWERPLUGINS_API __declspec( dllimport )
#endif
#define VIEWERPLUGINS_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define VIEWERPLUGINS_API __attribute__( ( visibility( "default" ) ) )
#define VIEWERPLUGINS_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define VIEWERPLUGINS_API
#define VIEWERPLUGINS_CLASS
#endif // EMSCRIPTEN
#endif
