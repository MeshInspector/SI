#pragma once
#ifdef _WIN32
#ifdef SMILEINSPECTOR_BASICUTILS_EXPORTS
#define BASICUTILS_API __declspec( dllexport )
#else
#define BASICUTILS_API __declspec( dllimport )
#endif
#define BASICUTILS_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define BASICUTILS_API __attribute__( ( visibility( "default" ) ) )
#define BASICUTILS_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define BASICUTILS_API
#define BASICUTILS_CLASS
#endif // EMSCRIPTEN
#endif
