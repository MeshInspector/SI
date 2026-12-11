#pragma once
#ifdef _WIN32
#ifdef GEOMETRY_EXPORTS
#define GEOMETRY_API __declspec( dllexport )
#else
#define GEOMETRY_API __declspec( dllimport )
#endif
#define GEOMETRY_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define GEOMETRY_API __attribute__( ( visibility( "default" ) ) )
#define GEOMETRY_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define GEOMETRY_API
#define GEOMETRY_CLASS
#endif // EMSCRIPTEN
#endif
