#pragma once
#ifdef _WIN32
#ifdef SETTINGS_EXPORTS
#define SETTINGS_API __declspec( dllexport )
#else
#define SETTINGS_API __declspec( dllimport )
#endif
#define SETTINGS_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define SETTINGS_API __attribute__( ( visibility( "default" ) ) )
#define SETTINGS_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define SETTINGS_API
#define SETTINGS_CLASS
#endif // EMSCRIPTEN
#endif
