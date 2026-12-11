#pragma once
#ifdef _WIN32
#ifdef DENTALGEOMETRY_EXPORTS
#define DENTALGEOMETRY_API __declspec( dllexport )
#else
#define DENTALGEOMETRY_API __declspec( dllimport )
#endif
#define DENTALGEOMETRY_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define DENTALGEOMETRY_API __attribute__( ( visibility( "default" ) ) )
#define DENTALGEOMETRY_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define DENTALGEOMETRY_API
#define DENTALGEOMETRY_CLASS
#endif // EMSCRIPTEN
#endif
