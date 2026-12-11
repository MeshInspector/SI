#pragma once
#ifdef _WIN32
#ifdef SMILEINSPECTOR_CORE_PLUGINS_EXPORTS
#define COREPLUGINS_API __declspec( dllexport )
#else
#define COREPLUGINS_API __declspec( dllimport )
#endif
#define COREPLUGINS_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define COREPLUGINS_API __attribute__( ( visibility( "default" ) ) )
#define COREPLUGINS_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define COREPLUGINS_API
#define COREPLUGINS_CLASS
#endif // EMSCRIPTEN
#endif
