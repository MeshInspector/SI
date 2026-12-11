#pragma once
#ifdef _WIN32
#ifdef DATAMODELUTILS_EXPORTS
#define DATAMODELUTILS_API __declspec( dllexport )
#else
#define DATAMODELUTILS_API __declspec( dllimport )
#endif
#define DATAMODELUTILS_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define DATAMODELUTILS_API __attribute__( ( visibility( "default" ) ) )
#define DATAMODELUTILS_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define DATAMODELUTILS_API
#define DATAMODELUTILS_CLASS
#endif // EMSCRIPTEN
#endif
