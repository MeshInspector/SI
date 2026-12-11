#pragma once
#ifdef _WIN32
#ifdef DATAMODEL_EXPORTS
#define DATAMODEL_API __declspec( dllexport )
#else
#define DATAMODEL_API __declspec( dllimport )
#endif
#define DATAMODEL_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define DATAMODEL_API __attribute__( ( visibility( "default" ) ) )
#define DATAMODEL_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define DATAMODEL_API
#define DATAMODEL_CLASS
#endif // EMSCRIPTEN
#endif
